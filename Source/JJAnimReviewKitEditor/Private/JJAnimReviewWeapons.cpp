#include "JJAnimReviewWeapons.h"
#include "JJAnimReviewChecks.h"
#include "JJAnimReviewTargets.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

#include <initializer_list>

namespace JJAnimReviewWeaponsPrivate
{
    constexpr const TCHAR* HoldCheck = TEXT("weapon_hold");
    constexpr const TCHAR* OverlapCheck = TEXT("weapon_overlap");
    constexpr const TCHAR* FloorCheck = TEXT("weapon_floor");
    constexpr double ReleaseMinimumSeconds = 0.1;
    constexpr double DurationToleranceSeconds = 1.e-4;

    struct FRangeRule
    {
        double Lower = 0.0;
        TOptional<double> Upper;
        TOptional<double> Failure;
        double MinimumSeconds = 0.0;
        FString Severity = TEXT("warning");
    };

    FJJReviewCheckResult& AddResult(TArray<FJJReviewCheckResult>& Results, const TCHAR* Check, const FString& Status)
    {
        FJJReviewCheckResult& Result = Results.AddDefaulted_GetRef();
        Result.Check = Check;
        Result.Status = Status;
        Result.Unit = TEXT("cm");
        return Result;
    }

    bool BeginCheck(TArray<FJJReviewCheckResult>& Results, const FJJReviewCheckContext& Context, const TCHAR* Check)
    {
        const auto* Skip = Context.SkipChecks.FindByPredicate([Check](const FJJReviewSkippedCheck& Item)
        {
            return Item.Check == Check;
        });
        if (Skip)
        {
            AddResult(Results, Check, TEXT("skipped")).Message = Skip->Reason;
            return false;
        }
        return true;
    }

    void AddMissingBone(TArray<FJJReviewCheckResult>& Results, const TCHAR* Check, const FString& Axis, const FString& Bone)
    {
        AddResult(Results, Check, TEXT("failed")).Message = Axis + TEXT(" | Missing configured bone: ") + Bone;
    }

    FTransform RigidBone(const FJJReviewPoseSample& Sample, int32 Bone)
    {
        FTransform Transform = Sample.ComponentTransforms[Bone].ToTransform();
        // The reference check uses position and rotation from pose.json, with no scale.
        Transform.SetScale3D(FVector::OneVector);
        return Transform;
    }

    double PointSegmentDistance(const FVector& Point, const FVector& Start, const FVector& End)
    {
        const FVector Delta = End - Start;
        const double LengthSquared = Delta.SizeSquared();
        double Fraction = 0.0;
        if (LengthSquared > 1.e-9)
        {
            Fraction = FMath::Clamp(FVector::DotProduct(Point - Start, Delta) / LengthSquared, 0.0, 1.0);
        }
        return FVector::Distance(Point, Start + Delta * Fraction);
    }

    double SegmentDistance(const FVector& FirstStart, const FVector& FirstEnd,
        const FVector& SecondStart, const FVector& SecondEnd)
    {
        // Match the reference script's denominators and parallel-segment cutoff.
        const FVector First = FirstEnd - FirstStart;
        const FVector Second = SecondEnd - SecondStart;
        const FVector Offset = FirstStart - SecondStart;
        const double FirstLength = First.SizeSquared();
        const double SecondLength = Second.SizeSquared();
        const double Cross = FVector::DotProduct(First, Second);
        const double FirstOffset = FVector::DotProduct(First, Offset);
        const double SecondOffset = FVector::DotProduct(Second, Offset);
        const double Denominator = FirstLength * SecondLength - Cross * Cross;
        constexpr double MinimumDenominator = 1.e-6;
        if (SecondLength <= MinimumDenominator)
        {
            // A sphere body shape is a point; the reference script only covers real segments.
            return PointSegmentDistance(SecondStart, FirstStart, FirstEnd);
        }

        double AlongFirst = 0.0;
        if (Denominator > MinimumDenominator)
        {
            AlongFirst = FMath::Clamp((Cross * SecondOffset - FirstOffset * SecondLength) / Denominator, 0.0, 1.0);
        }
        double AlongSecond = (Cross * AlongFirst + SecondOffset) / SecondLength;
        if (AlongSecond < 0.0 || AlongSecond > 1.0)
        {
            AlongSecond = FMath::Clamp(AlongSecond, 0.0, 1.0);
            if (FirstLength > 0.0)
            {
                AlongFirst = FMath::Clamp((AlongSecond * Cross - FirstOffset) / FirstLength, 0.0, 1.0);
            }
        }

        return FVector::Distance(FirstStart + First * AlongFirst, SecondStart + Second * AlongSecond);
    }

    template <typename Measure>
    void MeasureRanges(const FJJReviewPoseData& Pose, double StepSeconds, const TCHAR* Check, FName Bone,
        const FString& Axis, const FRangeRule& Rule, TArray<FJJReviewCheckResult>& Results, Measure MeasureAt)
    {
        int32 Start = INDEX_NONE;
        double Peak = 0.0;
        for (int32 Index = 0; Index <= Pose.Samples.Num(); ++Index)
        {
            if (Pose.Samples.IsValidIndex(Index))
            {
                const double Value = MeasureAt(Index);
                if (Value > Rule.Lower && (!Rule.Upper.IsSet() || Value < Rule.Upper.GetValue()))
                {
                    if (Start == INDEX_NONE)
                    {
                        Start = Index;
                        Peak = Value;
                    }
                    else
                    {
                        Peak = FMath::Max(Peak, Value);
                    }
                    continue;
                }
            }
            if (Start == INDEX_NONE)
            {
                continue;
            }

            const auto& First = Pose.Samples[Start];
            const auto& Last = Pose.Samples[Index - 1];
            const double Duration = Last.TimeSeconds - First.TimeSeconds + StepSeconds;
            if (Duration >= Rule.MinimumSeconds - DurationToleranceSeconds)
            {
                const bool bFailedOverlap = Rule.Failure.IsSet() && Peak > Rule.Failure.GetValue();
                auto& Result = AddResult(Results, Check, bFailedOverlap ? TEXT("failed") : Rule.Severity);
                Result.Bone = Bone;
                Result.StartFrame = First.SourceFrame;
                Result.EndFrame = Last.SourceFrame;
                Result.Measured = Peak;
                Result.Threshold = bFailedOverlap ? Rule.Failure.GetValue() : Rule.Lower;
                Result.Message = FString::Printf(TEXT("%s | %.1fcm"), *Axis, Peak);
            }
            Start = INDEX_NONE;
        }
    }

    bool Fail(FString& Error, const FString& Field, const TCHAR* Reason)
    {
        Error = Field + TEXT(": ") + Reason;
        return false;
    }

    bool ValidateFields(const FJsonObject& Object, std::initializer_list<const TCHAR*> Allowed, FString& Error)
    {
        for (const auto& Field : Object.Values)
        {
            const FStringView FieldName(Field.Key);
            bool bAllowed = false;
            for (const TCHAR* Key : Allowed)
            {
                if (FieldName.Equals(Key, ESearchCase::CaseSensitive))
                {
                    bAllowed = true;
                    break;
                }
            }
            if (!bAllowed)
            {
                return Fail(Error, FString(FieldName), TEXT("unknown field"));
            }
        }
        return true;
    }

    bool ReadString(const FJsonObject& Object, const TCHAR* Key, FString& Out, FString& Error, bool bOptional = false)
    {
        if (bOptional && !Object.HasField(Key))
        {
            return true;
        }
        if (!Object.HasTypedField<EJson::String>(Key) || !Object.TryGetStringField(Key, Out)
            || Out.TrimStartAndEnd().IsEmpty())
        {
            return Fail(Error, Key, TEXT("expected a non-empty string"));
        }
        return true;
    }

    bool ReadNumber(const FJsonObject& Object, const TCHAR* Key, double& Out, FString& Error, bool bOptional = false)
    {
        if (bOptional && !Object.HasField(Key))
        {
            return true;
        }
        if (!Object.HasTypedField<EJson::Number>(Key) || !Object.TryGetNumberField(Key, Out) || !FMath::IsFinite(Out))
        {
            return Fail(Error, Key, TEXT("expected a finite number"));
        }
        return true;
    }

    bool ReadVector(const FJsonObject& Object, const TCHAR* Key, FJJReviewVector& Out, FString& Error, bool bOptional = false)
    {
        if (bOptional && !Object.HasField(Key))
        {
            return true;
        }
        const TSharedPtr<FJsonObject>* Vector = nullptr;
        if (!Object.TryGetObjectField(Key, Vector) || !Vector || !Vector->IsValid())
        {
            return Fail(Error, Key, TEXT("expected a vector object"));
        }
        if (!ValidateFields(**Vector, { TEXT("x"), TEXT("y"), TEXT("z") }, Error)
            || !ReadNumber(**Vector, TEXT("x"), Out.X, Error, true)
            || !ReadNumber(**Vector, TEXT("y"), Out.Y, Error, true)
            || !ReadNumber(**Vector, TEXT("z"), Out.Z, Error, true))
        {
            Error = FString(Key) + TEXT(".") + Error;
            return false;
        }
        return true;
    }

    bool ReadPatterns(const FJsonObject& Object, const TCHAR* Key, TArray<FString>& Out, FString& Error, bool bOptional = false)
    {
        if (bOptional && !Object.HasField(Key))
        {
            return true;
        }
        const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
        if (!Object.TryGetArrayField(Key, Values) || (!bOptional && Values->IsEmpty()))
        {
            return Fail(Error, Key, TEXT("expected an array of wildcard strings"));
        }
        for (const TSharedPtr<FJsonValue>& Value : *Values)
        {
            FString Pattern;
            if (!Value || Value->Type != EJson::String || !Value->TryGetString(Pattern) || Pattern.TrimStartAndEnd().IsEmpty())
            {
                return Fail(Error, Key, TEXT("expected a non-empty wildcard string"));
            }
            Out.Add(MoveTemp(Pattern));
        }
        return true;
    }

    bool ReadShape(const FJsonObject& Object, FJJReviewWeaponShape& Shape, FString& Error)
    {
        if (!ValidateFields(Object, { TEXT("name"), TEXT("startCm"), TEXT("endCm"), TEXT("radiusCm") }, Error)
            || !ReadString(Object, TEXT("name"), Shape.Name, Error)
            || !ReadVector(Object, TEXT("startCm"), Shape.StartCm, Error)
            || !ReadVector(Object, TEXT("endCm"), Shape.EndCm, Error)
            || !ReadNumber(Object, TEXT("radiusCm"), Shape.RadiusCm, Error))
        {
            return false;
        }
        if (Shape.RadiusCm <= 0.0)
        {
            return Fail(Error, TEXT("radiusCm"), TEXT("must be positive"));
        }
        return true;
    }

    bool ReadHold(const FJsonObject& Object, FJJReviewWeaponHold& Hold, FString& Error)
    {
        if (!ValidateFields(Object, { TEXT("name"), TEXT("kind"), TEXT("bone"), TEXT("boneOffsetCm"),
                TEXT("startCm"), TEXT("endCm"), TEXT("radiusCm"), TEXT("maxCm"), TEXT("releaseCm"),
                TEXT("severity"), TEXT("clips") }, Error)
            || !ReadString(Object, TEXT("name"), Hold.Name, Error)
            || !ReadString(Object, TEXT("kind"), Hold.Kind, Error)
            || !ReadString(Object, TEXT("bone"), Hold.Bone, Error)
            || !ReadVector(Object, TEXT("boneOffsetCm"), Hold.BoneOffsetCm, Error, true)
            || !ReadVector(Object, TEXT("startCm"), Hold.StartCm, Error)
            || !ReadVector(Object, TEXT("endCm"), Hold.EndCm, Error)
            || !ReadNumber(Object, TEXT("radiusCm"), Hold.RadiusCm, Error, true)
            || !ReadNumber(Object, TEXT("maxCm"), Hold.MaxCm, Error, true)
            || !ReadNumber(Object, TEXT("releaseCm"), Hold.ReleaseCm, Error, true)
            || !ReadString(Object, TEXT("severity"), Hold.Severity, Error, true)
            || !ReadPatterns(Object, TEXT("clips"), Hold.Clips, Error, true))
        {
            return false;
        }
        const bool bRelease = Hold.Kind.Equals(TEXT("release"), ESearchCase::CaseSensitive);
        if (!bRelease && !Hold.Kind.Equals(TEXT("always"), ESearchCase::CaseSensitive))
        {
            return Fail(Error, TEXT("kind"), TEXT("expected always or release"));
        }
        if (!Hold.Severity.Equals(TEXT("failed"), ESearchCase::CaseSensitive)
            && !Hold.Severity.Equals(TEXT("warning"), ESearchCase::CaseSensitive))
        {
            return Fail(Error, TEXT("severity"), TEXT("expected failed or warning"));
        }
        if (Hold.RadiusCm < 0.0 || Hold.MaxCm < 0.0)
        {
            return Fail(Error, TEXT("radiusCm/maxCm"), TEXT("must be non-negative"));
        }
        if (bRelease && Hold.ReleaseCm <= Hold.MaxCm)
        {
            return Fail(Error, TEXT("releaseCm"), TEXT("must exceed maxCm"));
        }
        return true;
    }

    bool ValidateName(const FString& Name, TSet<FString>& Names, FString& Error)
    {
        if (Name.Contains(TEXT(" | ")))
        {
            return Fail(Error, Name, TEXT("name contains the separator ' | '"));
        }
        if (Names.Contains(Name))
        {
            return Fail(Error, Name, TEXT("duplicate name"));
        }
        Names.Add(Name);
        return true;
    }

    template <typename ItemType>
    bool ReadItems(const FJsonObject& Object, const TCHAR* Key,
        bool (*Read)(const FJsonObject&, ItemType&, FString&),
        TArray<ItemType>& Out, TSet<FString>& Names, FString& Error)
    {
        const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
        if (!Object.TryGetArrayField(Key, Values))
        {
            return Fail(Error, Key, TEXT("expected an array"));
        }
        for (int32 Index = 0; Index < Values->Num(); ++Index)
        {
            const FString ItemKey = FString::Printf(TEXT("%s[%d]"), Key, Index);
            const TSharedPtr<FJsonObject>* Item = nullptr;
            if (!(*Values)[Index] || !(*Values)[Index]->TryGetObject(Item) || !Item || !Item->IsValid())
            {
                return Fail(Error, ItemKey, TEXT("expected an object"));
            }
            ItemType& Entry = Out.AddDefaulted_GetRef();
            if (!Read(**Item, Entry, Error) || !ValidateName(Entry.Name, Names, Error))
            {
                Error = ItemKey + TEXT(".") + Error;
                return false;
            }
        }
        return true;
    }
}

bool JJAnimReviewWeapons::Parse(const FString& Json, FJJReviewWeapon& Weapon, FString& Error)
{
    using namespace JJAnimReviewWeaponsPrivate;

    Error.Reset();
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
    TSharedPtr<FJsonObject> Object;
    if (!FJsonSerializer::Deserialize(Reader, Object) || !Object)
    {
        Error = TEXT("expected a JSON object: ") + Reader->GetErrorMessage();
        return false;
    }

    FJJReviewWeapon Parsed;
    double Version = 0.0;
    if (!ValidateFields(*Object, { TEXT("schemaVersion"), TEXT("name"), TEXT("skeleton"), TEXT("mesh"),
            TEXT("bone"), TEXT("locationCm"), TEXT("rotationDegrees"), TEXT("clips"), TEXT("shapes"),
            TEXT("holds"), TEXT("ignoredBones"), TEXT("overlapWarningCm"), TEXT("overlapFailCm"),
            TEXT("floorWarningCm") }, Error)
        || !ReadNumber(*Object, TEXT("schemaVersion"), Version, Error))
    {
        return false;
    }
    if (Version != 1.0)
    {
        return Fail(Error, TEXT("schemaVersion"), TEXT("expected version 1"));
    }

    TSet<FString> WeaponName;
    TSet<FString> ItemNames;
    if (!ReadString(*Object, TEXT("name"), Parsed.Name, Error)
        || !ValidateName(Parsed.Name, WeaponName, Error)
        || !ReadString(*Object, TEXT("skeleton"), Parsed.Skeleton, Error)
        || !ReadString(*Object, TEXT("mesh"), Parsed.Mesh, Error)
        || !ReadString(*Object, TEXT("bone"), Parsed.Bone, Error)
        || !ReadVector(*Object, TEXT("locationCm"), Parsed.LocationCm, Error, true)
        || !ReadVector(*Object, TEXT("rotationDegrees"), Parsed.RotationDegrees, Error, true)
        || !ReadPatterns(*Object, TEXT("clips"), Parsed.Clips, Error)
        || !ReadItems(*Object, TEXT("shapes"), ReadShape, Parsed.Shapes, ItemNames, Error)
        || !ReadItems(*Object, TEXT("holds"), ReadHold, Parsed.Holds, ItemNames, Error)
        || !ReadPatterns(*Object, TEXT("ignoredBones"), Parsed.IgnoredBones, Error, true)
        || !ReadNumber(*Object, TEXT("overlapWarningCm"), Parsed.OverlapWarningCm, Error, true)
        || !ReadNumber(*Object, TEXT("overlapFailCm"), Parsed.OverlapFailCm, Error, true)
        || !ReadNumber(*Object, TEXT("floorWarningCm"), Parsed.FloorWarningCm, Error, true))
    {
        return false;
    }
    if (Parsed.OverlapFailCm < Parsed.OverlapWarningCm)
    {
        return Fail(Error, TEXT("overlapFailCm"), TEXT("must be at least overlapWarningCm"));
    }

    Weapon = MoveTemp(Parsed);
    return true;
}

bool JJAnimReviewWeapons::Load(const FString& Directory, TArray<FJJReviewWeapon>& Weapons, FString& Error)
{
    Weapons.Reset();
    Error.Reset();
    TArray<FString> Filenames;
    IFileManager::Get().FindFiles(Filenames, *(Directory / TEXT("*.json")), true, false);
    Filenames.Sort();

    TArray<FJJReviewWeapon> Loaded;
    TSet<FString> Names;
    for (const FString& Filename : Filenames)
    {
        FString Json;
        if (!FFileHelper::LoadFileToString(Json, *(Directory / Filename)))
        {
            return JJAnimReviewWeaponsPrivate::Fail(Error, Filename, TEXT("cannot read weapon configuration"));
        }
        FJJReviewWeapon& Weapon = Loaded.AddDefaulted_GetRef();
        if (!Parse(Json, Weapon, Error) || !JJAnimReviewWeaponsPrivate::ValidateName(Weapon.Name, Names, Error))
        {
            Error = Filename + TEXT(": ") + Error;
            return false;
        }
    }
    Weapons = MoveTemp(Loaded);
    return true;
}

bool JJAnimReviewWeapons::Matches(const FString& Value, const TArray<FString>& Patterns)
{
    return Patterns.ContainsByPredicate([&Value](const FString& Pattern)
    {
        return Value.MatchesWildcard(Pattern, ESearchCase::IgnoreCase);
    });
}

void JJAnimReviewWeapons::Filter(const FString& Asset, const FString& Skeleton, TArray<FJJReviewWeapon>& Weapons)
{
    Weapons.RemoveAll([&](const FJJReviewWeapon& Weapon)
    {
        return !Weapon.Skeleton.Equals(Skeleton, ESearchCase::IgnoreCase) || !Matches(Asset, Weapon.Clips);
    });
}

bool JJAnimReviewWeapons::IsCheck(const FString& Check)
{
    return Check == JJAnimReviewWeaponsPrivate::HoldCheck
        || Check == JJAnimReviewWeaponsPrivate::OverlapCheck
        || Check == JJAnimReviewWeaponsPrivate::FloorCheck;
}

FString JJAnimReviewWeapons::SummaryLine(const FString& TargetLine, const TArray<FJJReviewWeapon>& Weapons,
    bool bSettingsUnavailable)
{
    if (Weapons.IsEmpty() && !bSettingsUnavailable)
    {
        return TargetLine;
    }
    TArray<FString> Names;
    for (const FJJReviewWeapon& Weapon : Weapons)
    {
        Names.Add(Weapon.Name);
    }

    FString Result = TargetLine;
    if (!Result.IsEmpty())
    {
        Result += TEXT(" / ");
    }
    Result += TEXT("무기: ");
    Result += bSettingsUnavailable ? TEXT("설정을 읽을 수 없음") : FString::Join(Names, TEXT(", "));
    return Result;
}

TArray<FJJReviewCheckResult> JJAnimReviewWeapons::Evaluate(const FString& Asset, const TArray<FJJReviewWeapon>& Weapons,
    const FJJReviewPoseData& Pose, const FJJReviewCheckContext& Context, double GroundHeightCm)
{
    using namespace JJAnimReviewWeaponsPrivate;

    TArray<FJJReviewCheckResult> Results;
    if (Weapons.IsEmpty() || Pose.Samples.IsEmpty())
    {
        return Results;
    }

    const bool bHold = BeginCheck(Results, Context, HoldCheck);
    const bool bOverlap = BeginCheck(Results, Context, OverlapCheck);
    const bool bFloor = BeginCheck(Results, Context, FloorCheck);
    const double StepSeconds = static_cast<double>(Pose.RateDenominator) / Pose.RateNumerator;

    for (const FJJReviewWeapon& Weapon : Weapons)
    {
        const int32 AttachBone = Pose.BoneNames.IndexOfByKey(FName(*Weapon.Bone));
        if (AttachBone == INDEX_NONE)
        {
            for (const TCHAR* Check : { HoldCheck, OverlapCheck, FloorCheck })
            {
                if ((Check == HoldCheck && bHold) || (Check == OverlapCheck && bOverlap) || (Check == FloorCheck && bFloor))
                {
                    AddMissingBone(Results, Check, Weapon.Name, Weapon.Bone);
                }
            }
            continue;
        }

        TArray<FTransform> WeaponTransforms;
        WeaponTransforms.Reserve(Pose.Samples.Num());
        for (const FJJReviewPoseSample& Sample : Pose.Samples)
        {
            WeaponTransforms.Add(RigidBone(Sample, AttachBone));
        }

        if (bHold)
        {
            for (const FJJReviewWeaponHold& Hold : Weapon.Holds)
            {
                if (!Hold.Clips.IsEmpty() && !Matches(Asset, Hold.Clips))
                {
                    continue;
                }

                const FString Axis = Weapon.Name + TEXT(" ") + Hold.Name;
                const FName HoldBone(*Hold.Bone);
                const int32 Hand = Pose.BoneNames.IndexOfByKey(HoldBone);
                if (Hand == INDEX_NONE)
                {
                    AddMissingBone(Results, HoldCheck, Axis, Hold.Bone);
                    continue;
                }

                const FVector Offset = JJAnimReviewTargets::Vector(Hold.BoneOffsetCm);
                const FVector Start = JJAnimReviewTargets::Vector(Hold.StartCm);
                const FVector End = JJAnimReviewTargets::Vector(Hold.EndCm);
                FRangeRule Rule;
                Rule.Lower = Hold.MaxCm;
                Rule.Severity = Hold.Severity;
                if (Hold.Kind == TEXT("release"))
                {
                    Rule.Upper = Hold.ReleaseCm;
                    Rule.MinimumSeconds = ReleaseMinimumSeconds;
                }
                MeasureRanges(Pose, StepSeconds, HoldCheck, HoldBone, Axis, Rule, Results, [&](int32 Index)
                {
                    const FVector HandPoint = RigidBone(Pose.Samples[Index], Hand).TransformPosition(Offset);
                    const FVector LocalPoint = WeaponTransforms[Index].InverseTransformPosition(HandPoint);
                    return FMath::Max(0.0, PointSegmentDistance(LocalPoint, Start, End) - Hold.RadiusCm);
                });
            }
        }

        if (bOverlap && !Context.bHasWeaponPhysicsAsset
            && !Results.ContainsByPredicate([](const FJJReviewCheckResult& Result)
            {
                return Result.Check == OverlapCheck && Result.Status == TEXT("skipped");
            }))
        {
            AddResult(Results, OverlapCheck, TEXT("skipped")).Message = TEXT("PhysicsAsset is missing.");
        }

        for (const FJJReviewWeaponShape& Shape : Weapon.Shapes)
        {
            FJJReviewBodyShape Capsule;
            Capsule.Start = JJAnimReviewTargets::Vector(Shape.StartCm);
            Capsule.End = JJAnimReviewTargets::Vector(Shape.EndCm);
            Capsule.Radius = Shape.RadiusCm;
            const FString Axis = Weapon.Name + TEXT(" ") + Shape.Name;

            if (bOverlap && Context.bHasWeaponPhysicsAsset)
            {
                FRangeRule Rule;
                Rule.Lower = Weapon.OverlapWarningCm;
                Rule.Failure = Weapon.OverlapFailCm;
                for (int32 Bone = 0; Bone < Pose.BoneNames.Num(); ++Bone)
                {
                    const FName BodyBone = Pose.BoneNames[Bone];
                    const auto* BodyShapes = Context.WeaponBodyShapes.Find(BodyBone);
                    if (!BodyShapes || BodyShapes->IsEmpty() || Matches(BodyBone.ToString(), Weapon.IgnoredBones))
                    {
                        continue;
                    }
                    MeasureRanges(Pose, StepSeconds, OverlapCheck, BodyBone, Axis, Rule, Results, [&](int32 Index)
                    {
                        const FTransform Body = RigidBone(Pose.Samples[Index], Bone);
                        double Depth = -TNumericLimits<double>::Max();
                        for (const FJJReviewBodyShape& BodyShape : *BodyShapes)
                        {
                            Depth = FMath::Max(Depth, JJAnimReviewChecks::OverlapDepth(
                                Capsule, WeaponTransforms[Index], BodyShape, Body, SegmentDistance));
                        }
                        return Depth;
                    });
                }
            }

            if (bFloor)
            {
                FRangeRule Rule;
                Rule.Lower = Weapon.FloorWarningCm;
                MeasureRanges(Pose, StepSeconds, FloorCheck, Pose.BoneNames[AttachBone], Axis, Rule, Results, [&](int32 Index)
                {
                    const FTransform& Transform = WeaponTransforms[Index];
                    const double LowestEnd = FMath::Min(Transform.TransformPosition(Capsule.Start).Z,
                        Transform.TransformPosition(Capsule.End).Z);
                    return GroundHeightCm - (LowestEnd - Capsule.Radius);
                });
            }
        }
    }

    for (const TCHAR* Check : { HoldCheck, OverlapCheck, FloorCheck })
    {
        if (!Results.ContainsByPredicate([Check](const FJJReviewCheckResult& Result)
            {
                return Result.Check == Check;
            }))
        {
            AddResult(Results, Check, TEXT("passed"));
        }
    }
    return Results;
}
