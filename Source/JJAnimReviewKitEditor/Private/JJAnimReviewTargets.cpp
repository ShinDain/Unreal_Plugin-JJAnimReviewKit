#include "JJAnimReviewTargets.h"
#include "JJAnimReviewModel.h"

namespace JJAnimReviewTargetsPrivate
{
    bool Finite(const FJJReviewVector& V)
    {
        return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z);
    }

    bool InRange(double Value, double Min, double Max)
    {
        return FMath::IsFinite(Value) && Value >= Min && Value <= Max;
    }

    FString CheckName(const FJJReviewBoxRule& Rule)
    {
        return Rule.Kind == TEXT("contact") ? TEXT("box_contact") : TEXT("box_inside");
    }

    FString RuleLabel(const FJJReviewBoxRule& Rule)
    {
        FString Label = TEXT("target=") + Rule.Box;
        if (Rule.Kind == TEXT("contact"))
        {
            Label += TEXT(" ") + Rule.Face;
        }
        if (Rule.StartFrame == -1)
        {
            return Label + TEXT(" 전체");
        }
        return Label + FString::Printf(TEXT(" %d–%df"), Rule.StartFrame, Rule.EndFrame);
    }

    double SignedSurface(const FVector& Point, const FVector& Half)
    {
        const FVector Q = Point.GetAbs() - Half;
        return FVector(FMath::Max(0.0, Q.X), FMath::Max(0.0, Q.Y), FMath::Max(0.0, Q.Z)).Size()
            + FMath::Min(0.0, Q.GetMax());
    }
}

bool JJAnimReviewTargets::ValidateTargets(const FJJReviewTargets& Targets, const FString& Asset, FString& Error)
{
    using namespace JJAnimReviewTargetsPrivate;
    if (Targets.SchemaVersion != 2 || !Targets.Asset.Equals(Asset, ESearchCase::IgnoreCase))
    {
        Error = TEXT("Invalid targets schema or asset identity");
        return false;
    }
    TSet<FString> Names;
    for (const FJJReviewBox& Box : Targets.Boxes)
    {
        const FString Name = Box.Name.ToLower();
        if (Box.Name.TrimStartAndEnd().IsEmpty() || Box.Name.Len() > 40 || Box.Name.Contains(TEXT("|"))
            || Box.Name.Contains(TEXT("\n")) || Box.Name.Contains(TEXT("\r")) || Names.Contains(Name)
            || !InRange(Box.SizeCm.X, 1, 10000) || !InRange(Box.SizeCm.Y, 1, 10000)
            || !InRange(Box.SizeCm.Z, 1, 10000) || !Finite(Box.LocationCm) || !Finite(Box.RotationDegrees)
            || (!Box.Anchor.Kind.Equals(TEXT("floor"), ESearchCase::CaseSensitive)
                && !Box.Anchor.Kind.Equals(TEXT("bone"), ESearchCase::CaseSensitive)
                && !Box.Anchor.Kind.Equals(TEXT("weapon"), ESearchCase::CaseSensitive)
                && !Box.Anchor.Kind.Equals(TEXT("partner"), ESearchCase::CaseSensitive))
            || (Box.Anchor.Kind != TEXT("floor") && Box.Anchor.Socket.IsNone())
            || (Box.Anchor.Kind == TEXT("weapon") && Box.Anchor.WeaponMesh.TrimStartAndEnd().IsEmpty()))
        {
            Error = TEXT("Invalid or duplicate target box: ") + Box.Name;
            return false;
        }
        Names.Add(Name);
    }
    const TArray<FString> Faces = {TEXT("any"), TEXT("+X"), TEXT("-X"), TEXT("+Y"), TEXT("-Y"), TEXT("+Z"), TEXT("-Z")};
    TSet<FString> Keys;
    for (const FJJReviewBoxRule& Rule : Targets.Rules)
    {
        const bool bContact = Rule.Kind.Equals(TEXT("contact"), ESearchCase::CaseSensitive);
        const bool bAvoid = Rule.Kind.Equals(TEXT("avoid"), ESearchCase::CaseSensitive);
        const bool bFace = Faces.ContainsByPredicate([&](const FString& Face)
        {
            return Face.Equals(Rule.Face, ESearchCase::CaseSensitive);
        });
        if (!Names.Contains(Rule.Box.ToLower()) || (!bContact && !bAvoid)
            || (bContact && !bFace) || Rule.Bones.IsEmpty()
            || !InRange(Rule.RadiusCm, 0, 100) || !InRange(Rule.ToleranceCm, 0, 100)
            || !((Rule.StartFrame == -1 && Rule.EndFrame == -1) || (Rule.StartFrame >= 0 && Rule.EndFrame >= Rule.StartFrame)))
        {
            Error = TEXT("Invalid target rule: ") + Rule.Box;
            return false;
        }
        for (FName Bone : Rule.Bones)
        {
            const FString Key = CheckName(Rule) + TEXT("|") + RuleLabel(Rule).ToLower() + TEXT("|") + Bone.ToString().ToLower();
            if (Bone.IsNone() || Keys.Contains(Key))
            {
                Error = TEXT("Invalid or duplicate target rule bone: ") + Rule.Box + TEXT(" ") + Bone.ToString();
                return false;
            }
            Keys.Add(Key);
        }
    }
    TSet<FString> PartnerNames;
    bool bAttachMe = false;
    for (const auto& Partner : Targets.Partners)
    {
        const FString Name = Partner.Name.ToLower();
        const bool bOffset = Partner.Align.Equals(TEXT("offset"), ESearchCase::CaseSensitive);
        const bool bAttachToMe = Partner.Align.Equals(TEXT("attach_to_me"), ESearchCase::CaseSensitive);
        const bool bAttach = Partner.Align.Equals(TEXT("attach_me"), ESearchCase::CaseSensitive);
        if (Name.TrimStartAndEnd().IsEmpty() || Name.Len() > 40 || Name.Contains(TEXT("|"))
            || Name.Contains(TEXT("\n")) || Name.Contains(TEXT("\r")) || Names.Contains(Name)
            || (!bOffset && !bAttachToMe && !bAttach) || (!bOffset && Partner.Socket.IsNone())
            || (bAttach && bAttachMe) || !InRange(Partner.StartOffsetSeconds, -600, 600)
            || !Finite(Partner.LocationCm) || !Finite(Partner.RotationDegrees)
            || !Finite(Partner.MeshLocationCm) || !Finite(Partner.MeshRotationDegrees))
        {
            Error = TEXT("Invalid or duplicate partner: ") + Partner.Name;
            return false;
        }
        Names.Add(Name);
        PartnerNames.Add(Name);
        bAttachMe |= bAttach;
    }
    for (const auto& Box : Targets.Boxes)
    {
        if (Box.Anchor.Kind == TEXT("partner") && !PartnerNames.Contains(Box.Anchor.Partner.ToLower()))
        {
            Error = TEXT("Missing partner anchor: ") + Box.Name;
            return false;
        }
    }
    for (int32 Index = 0; Index < Targets.DistanceRules.Num(); ++Index)
    {
        const auto& Rule = Targets.DistanceRules[Index];
        if (!PartnerNames.Contains(Rule.Partner.ToLower()) || Rule.MyBone.IsNone() || Rule.PartnerBone.IsNone()
            || !InRange(Rule.MaxCm, 0, 1000)
            || !((Rule.StartFrame == -1 && Rule.EndFrame == -1) || (Rule.StartFrame >= 0 && Rule.EndFrame >= Rule.StartFrame)))
        {
            Error = TEXT("Invalid partner distance rule: ") + Rule.Partner;
            return false;
        }
        for (int32 Previous = 0; Previous < Index; ++Previous)
        {
            const auto& Other = Targets.DistanceRules[Previous];
            if (Other.Partner == Rule.Partner && Other.MyBone == Rule.MyBone && Other.PartnerBone == Rule.PartnerBone
                && (Other.StartFrame == -1 || Rule.StartFrame == -1
                    || (Other.StartFrame <= Rule.EndFrame && Rule.StartFrame <= Other.EndFrame)))
            {
                Error = TEXT("Overlapping partner distance rule: ") + Rule.Partner;
                return false;
            }
        }
    }
    return true;
}

bool JJAnimReviewTargets::Equal(const FJJReviewTargets& A, const FJJReviewTargets& B)
{
    FString JsonA;
    FString JsonB;
    return JJAnimReviewModel::ToJson(A, JsonA) && JJAnimReviewModel::ToJson(B, JsonB)
        && JsonA.Equals(JsonB, ESearchCase::CaseSensitive);
}

bool JJAnimReviewTargets::IsTargetCheck(const FString& Check)
{
    return Check == TEXT("box_contact") || Check == TEXT("box_inside") || Check == TEXT("partner_distance");
}

FVector JJAnimReviewTargets::Vector(const FJJReviewVector& Value)
{
    return FVector(Value.X, Value.Y, Value.Z);
}

FJJReviewVector JJAnimReviewTargets::Vector(const FVector& Value)
{
    FJJReviewVector Result;
    Result.X = Value.X;
    Result.Y = Value.Y;
    Result.Z = Value.Z;
    return Result;
}

FTransform JJAnimReviewTargets::BoxTransform(const FJJReviewBox& Box, const FTransform& Anchor)
{
    const FRotator Rotation(Box.RotationDegrees.Y, Box.RotationDegrees.Z, Box.RotationDegrees.X);
    FTransform Result = FTransform(Rotation, Vector(Box.LocationCm)) * Anchor;
    Result.SetScale3D(FVector::OneVector);
    return Result;
}

bool JJAnimReviewTargets::AnchorTransform(const FJJReviewResolvedBox& Box, const FJJReviewPoseData& Pose,
    const FJJReviewPoseSample& Sample, FTransform& Transform)
{
    if (!Box.Error.IsEmpty())
    {
        return false;
    }
    Transform = FTransform::Identity;
    if (Box.Box.Anchor.Kind == TEXT("floor"))
    {
        return true;
    }
    const int32 Index = Pose.BoneNames.IndexOfByKey(Box.Bone);
    if (!Sample.ComponentTransforms.IsValidIndex(Index))
    {
        return false;
    }
    Transform = Box.Local * Sample.ComponentTransforms[Index].ToTransform();
    return true;
}

double JJAnimReviewTargets::Gap(const FTransform& Box, const FVector& Size, const FVector& Bone, const FJJReviewBoxRule& Rule)
{
    const FVector Point = Box.InverseTransformPositionNoScale(Bone);
    const FVector Half = Size * 0.5;
    if (Rule.Kind == TEXT("avoid"))
    {
        return Rule.RadiusCm - JJAnimReviewTargetsPrivate::SignedSurface(Point, Half);
    }
    if (Rule.Face == TEXT("any"))
    {
        return JJAnimReviewTargetsPrivate::SignedSurface(Point, Half) - Rule.RadiusCm;
    }
    const int32 Axis = Rule.Face.EndsWith(TEXT("X")) ? 0 : (Rule.Face.EndsWith(TEXT("Y")) ? 1 : 2);
    const double Sign = Rule.Face.StartsWith(TEXT("+")) ? 1.0 : -1.0;
    FVector Closest = Point;
    Closest[Axis] = Sign * Half[Axis];
    bool bInside = true;
    for (int32 I = 0; I < 3; ++I)
    {
        if (I != Axis)
        {
            Closest[I] = FMath::Clamp(Point[I], -Half[I], Half[I]);
            bInside &= FMath::Abs(Point[I]) <= Half[I];
        }
    }
    if (bInside)
    {
        return Sign * Point[Axis] - Half[Axis] - Rule.RadiusCm;
    }
    return FMath::Max(0.0, FVector::Distance(Point, Closest) - Rule.RadiusCm);
}

bool JJAnimReviewTargets::Violates(const FTransform& Box, const FVector& Size, const FVector& Bone, const FJJReviewBoxRule& Rule)
{
    const double Distance = Gap(Box, Size, Bone, Rule);
    return (Rule.Kind == TEXT("contact") ? FMath::Abs(Distance) : Distance) > Rule.ToleranceCm;
}

bool JJAnimReviewTargets::Applies(const FJJReviewBoxRule& Rule, int32 Frame)
{
    return Rule.StartFrame == -1 || (Frame >= Rule.StartFrame && Frame <= Rule.EndFrame);
}

bool JJAnimReviewTargets::BoxFailed(const FJJReviewResolvedTargets& Targets, const FJJReviewResolvedBox& Box,
    const FJJReviewPoseData& Pose, const FJJReviewPoseSample& Sample, const FTransform& Transform)
{
    FJJReviewSceneFrame Frame;
    const FJJReviewPoseSample* Applied = &Sample;
    if (!Targets.Partners.IsEmpty())
    {
        Frame = SceneFrame(Targets, Pose, Sample);
        Applied = &Frame.MyPose;
    }
    for (const auto& Rule : Targets.Rules)
    {
        if (Rule.Box != Box.Box.Name || !Applies(Rule, Sample.SourceFrame))
        {
            continue;
        }
        for (FName Bone : Rule.Bones)
        {
            const int32 Index = Pose.BoneNames.IndexOfByKey(Bone);
            if (!Sample.ComponentTransforms.IsValidIndex(Index)
                || !Frame.bValid || Violates(Transform, Vector(Box.Box.SizeCm),
                    Frame.MyComponent.TransformPosition(Applied->ComponentTransforms[Index].ToTransform().GetLocation()), Rule))
            {
                return true;
            }
        }
    }
    return false;
}

TArray<FJJReviewCheckResult> JJAnimReviewTargets::Evaluate(const FJJReviewResolvedTargets& Targets,
    const FJJReviewPoseData& Pose, const TArray<FJJReviewSkippedCheck>& Skips, TArray<FString>& Warnings)
{
    using namespace JJAnimReviewTargetsPrivate;
    TArray<FJJReviewCheckResult> Results;
    TSet<FString> Active;
    TSet<FString> Failed;
    const int32 Count = FMath::Min(Pose.Samples.Num(), 10000);
    FString SceneError;
    for (const auto& Partner : Targets.Partners)
    {
        if (Partner.Partner.Align == TEXT("attach_me") && !Partner.Error.IsEmpty())
        {
            SceneError = Partner.Partner.Name + TEXT(": ") + Partner.Error;
        }
    }
    for (const FJJReviewResolvedBox& Box : Targets.Boxes)
    {
        bool bHasRule = false;
        for (const FJJReviewBoxRule& Rule : Targets.Rules)
        {
            if (Rule.Box != Box.Box.Name)
            {
                continue;
            }
            bHasRule = true;
            const FString Check = CheckName(Rule);
            if (Skips.ContainsByPredicate([&](const FJJReviewSkippedCheck& Skip)
            {
                return Skip.Check == Check;
            }))
            {
                continue;
            }
            Active.Add(Check);
            auto Failure = [&](const FString& Reason)
            {
                FJJReviewCheckResult& Result = Results.AddDefaulted_GetRef();
                Result.Check = Check;
                Result.Status = TEXT("failed");
                Result.Threshold = Rule.ToleranceCm;
                Result.Unit = TEXT("cm");
                Result.Message = RuleLabel(Rule) + TEXT(": ") + Reason;
                Failed.Add(Check);
            };
            if (!SceneError.IsEmpty())
            {
                Failure(SceneError);
                continue;
            }
            const bool bMyAnchor = Box.Box.Anchor.Kind == TEXT("bone") || Box.Box.Anchor.Kind == TEXT("weapon");
            if (!Box.Error.IsEmpty() || (bMyAnchor && !Pose.BoneNames.Contains(Box.Bone)))
            {
                Failure(Box.Error.IsEmpty() ? TEXT("Missing anchor bone") : Box.Error);
                continue;
            }
            bool bMissing = false;
            for (FName Bone : Rule.Bones)
            {
                bMissing |= !Pose.BoneNames.Contains(Bone);
            }
            if (bMissing)
            {
                Failure(TEXT("Missing rule bone"));
            }
            if (Pose.Samples.IsEmpty() || (Rule.StartFrame != -1 &&
                (Rule.StartFrame > Pose.Samples.Last().SourceFrame || Rule.EndFrame < Pose.Samples[0].SourceFrame)))
            {
                Failure(TEXT("Rule range does not overlap clip"));
                continue;
            }
            if (Rule.StartFrame != -1 && (Rule.EndFrame > Pose.Samples.Last().SourceFrame || Rule.StartFrame < Pose.Samples[0].SourceFrame))
            {
                Warnings.Add(RuleLabel(Rule) + TEXT(": rule range clipped to animation"));
            }
            for (FName Bone : Rule.Bones)
            {
                const int32 BoneIndex = Pose.BoneNames.IndexOfByKey(Bone);
                if (BoneIndex == INDEX_NONE)
                {
                    continue;
                }
                int32 Last = INDEX_NONE;
                bool bLastPenetration = false;
                for (int32 I = 0; I < Count; ++I)
                {
                    const auto& Sample = Pose.Samples[I];
                    if (!Applies(Rule, Sample.SourceFrame))
                    {
                        continue;
                    }
                    FJJReviewSceneFrame Frame;
                    const FJJReviewPoseSample* Applied = &Sample;
                    FTransform Anchor;
                    bool bAnchorValid = false;
                    if (Targets.Partners.IsEmpty())
                    {
                        bAnchorValid = AnchorTransform(Box, Pose, Sample, Anchor);
                    }
                    else
                    {
                        Frame = SceneFrame(Targets, Pose, Sample);
                        Applied = &Frame.MyPose;
                        bAnchorValid = SceneAnchor(Targets, Box, Pose, Frame, Anchor);
                    }
                    if (!bAnchorValid || !Applied->ComponentTransforms.IsValidIndex(BoneIndex))
                    {
                        Failure(TEXT("Missing pose transform"));
                        break;
                    }
                    const double Distance = Gap(BoxTransform(Box.Box, Anchor), Vector(Box.Box.SizeCm),
                        Frame.MyComponent.TransformPosition(Applied->ComponentTransforms[BoneIndex].ToTransform().GetLocation()), Rule);
                    const double Measured = Rule.Kind == TEXT("contact") ? FMath::Abs(Distance) : Distance;
                    if (Measured <= Rule.ToleranceCm)
                    {
                        Last = INDEX_NONE;
                        continue;
                    }
                    const bool bPenetration = Rule.Kind == TEXT("avoid") || Distance < 0;
                    if (Last != INDEX_NONE && bLastPenetration == bPenetration && Results[Last].EndFrame == Sample.SourceFrame - 1)
                    {
                        Results[Last].EndFrame = Sample.SourceFrame;
                        Results[Last].Measured = FMath::Max(Results[Last].Measured, Measured);
                        continue;
                    }
                    Last = Results.AddDefaulted();
                    bLastPenetration = bPenetration;
                    auto& Result = Results[Last];
                    Result.Check = Check;
                    Result.Status = TEXT("failed");
                    Result.Bone = Bone;
                    Result.StartFrame = Sample.SourceFrame;
                    Result.EndFrame = Sample.SourceFrame;
                    Result.Measured = Measured;
                    Result.Threshold = Rule.ToleranceCm;
                    Result.Unit = TEXT("cm");
                    Result.Message = RuleLabel(Rule) + (bPenetration ? TEXT(" 파고듦") : TEXT(" 떨어짐"));
                    Failed.Add(Check);
                }
            }
        }
        if (!bHasRule)
        {
            const int32 Partner = PartnerIndex(Targets, Box.Box.Anchor.Partner);
            const bool bUnresolvedPartner = Box.Box.Anchor.Kind == TEXT("partner") && Targets.Partners.IsValidIndex(Partner)
                && !Targets.Partners[Partner].Error.IsEmpty();
            if (!Box.Error.IsEmpty() && !bUnresolvedPartner)
            {
                Warnings.Add(Box.Box.Name + TEXT(": ") + Box.Error);
            }
            else if ((Box.Box.Anchor.Kind == TEXT("bone") || Box.Box.Anchor.Kind == TEXT("weapon")) && !Pose.BoneNames.Contains(Box.Bone))
            {
                Warnings.Add(Box.Box.Name + TEXT(": Missing anchor bone"));
            }
        }
    }
    const FString DistanceCheck = TEXT("partner_distance");
    const bool bSkipDistance = Skips.ContainsByPredicate([&](const FJJReviewSkippedCheck& Skip)
    {
        return Skip.Check == DistanceCheck;
    });
    for (const auto& Partner : Targets.Partners)
    {
        const bool bUsed = (!bSkipDistance && Targets.DistanceRules.ContainsByPredicate([&](const FJJReviewDistanceRule& Rule)
        {
            return Rule.Partner == Partner.Partner.Name;
        })) || Targets.Rules.ContainsByPredicate([&](const FJJReviewBoxRule& Rule)
        {
            if (Skips.ContainsByPredicate([&](const FJJReviewSkippedCheck& Skip)
            {
                return Skip.Check == JJAnimReviewTargetsPrivate::CheckName(Rule);
            }))
            {
                return false;
            }
            return Partner.Partner.Align == TEXT("attach_me") || Targets.Boxes.ContainsByPredicate([&](const FJJReviewResolvedBox& Box)
            {
                return Box.Box.Name == Rule.Box && Box.Box.Anchor.Partner == Partner.Partner.Name;
            });
        }) || (!bSkipDistance && Partner.Partner.Align == TEXT("attach_me") && !Targets.DistanceRules.IsEmpty());
        if (!bUsed && !Partner.Error.IsEmpty())
        {
            Warnings.Add(Partner.Partner.Name + TEXT(": ") + Partner.Error);
        }
    }
    if (!bSkipDistance)
    {
        for (const auto& Rule : Targets.DistanceRules)
        {
            Active.Add(DistanceCheck);
            FString Label = TEXT("target=") + Rule.Partner + TEXT(" ") + Rule.PartnerBone.ToString();
            if (Rule.StartFrame == -1)
            {
                Label += TEXT(" 전체");
            }
            else
            {
                Label += FString::Printf(TEXT(" %d–%df"), Rule.StartFrame, Rule.EndFrame);
            }
            auto Failure = [&](const FString& Reason)
            {
                auto& Result = Results.AddDefaulted_GetRef();
                Result.Check = DistanceCheck;
                Result.Status = TEXT("failed");
                Result.Unit = TEXT("cm");
                Result.Threshold = Rule.MaxCm;
                Result.Message = Label + TEXT(": ") + Reason;
                Failed.Add(DistanceCheck);
            };
            const int32 Index = PartnerIndex(Targets, Rule.Partner);
            if (!SceneError.IsEmpty())
            {
                Failure(SceneError);
                continue;
            }
            if (!Targets.Partners.IsValidIndex(Index) || !Targets.Partners[Index].Error.IsEmpty())
            {
                Failure(Targets.Partners.IsValidIndex(Index) ? Targets.Partners[Index].Error : TEXT("Missing partner"));
                continue;
            }
            const auto& Partner = Targets.Partners[Index];
            TArray<FString> Missing;
            if (!Pose.BoneNames.Contains(Rule.MyBone))
            {
                Missing.Add(Rule.MyBone.ToString());
            }
            if (!Partner.Data || !Partner.Data->Pose.BoneNames.Contains(Rule.PartnerBone))
            {
                Missing.Add(Rule.PartnerBone.ToString());
            }
            if (!Missing.IsEmpty())
            {
                Failure(TEXT("Missing rule bone: ") + FString::Join(Missing, TEXT(", ")));
                continue;
            }
            if (Pose.Samples.IsEmpty() || (Rule.StartFrame != -1
                && (Rule.StartFrame > Pose.Samples.Last().SourceFrame || Rule.EndFrame < Pose.Samples[0].SourceFrame)))
            {
                Failure(TEXT("Rule range does not overlap clip"));
                continue;
            }
            if (Rule.StartFrame != -1 && (Rule.EndFrame > Pose.Samples.Last().SourceFrame || Rule.StartFrame < Pose.Samples[0].SourceFrame))
            {
                Warnings.Add(Label + TEXT(": rule range clipped to animation"));
            }
            int32 Last = INDEX_NONE;
            for (int32 I = 0; I < Count; ++I)
            {
                const auto& Sample = Pose.Samples[I];
                if (!Applies(Rule, Sample.SourceFrame))
                {
                    continue;
                }
                const auto Frame = SceneFrame(Targets, Pose, Sample);
                FVector MyPoint;
                FVector PartnerPoint;
                if (!DistancePoints(Targets, Rule, Pose, Frame, MyPoint, PartnerPoint))
                {
                    Failure(TEXT("Missing pose transform"));
                    break;
                }
                const double Distance = FVector::Distance(MyPoint, PartnerPoint);
                if (Distance <= Rule.MaxCm)
                {
                    Last = INDEX_NONE;
                    continue;
                }
                if (Last != INDEX_NONE && Results[Last].EndFrame == Sample.SourceFrame - 1)
                {
                    Results[Last].EndFrame = Sample.SourceFrame;
                    Results[Last].Measured = FMath::Max(Results[Last].Measured, Distance);
                    continue;
                }
                Last = Results.AddDefaulted();
                auto& Result = Results[Last];
                Result.Check = DistanceCheck;
                Result.Status = TEXT("failed");
                Result.Bone = Rule.MyBone;
                Result.StartFrame = Sample.SourceFrame;
                Result.EndFrame = Sample.SourceFrame;
                Result.Measured = Distance;
                Result.Threshold = Rule.MaxCm;
                Result.Unit = TEXT("cm");
                Result.Message = Label + TEXT(" 멀어짐");
                Failed.Add(DistanceCheck);
            }
        }
    }
    for (const FString& Check : Active)
    {
        if (!Failed.Contains(Check))
        {
            auto& Result = Results.AddDefaulted_GetRef();
            Result.Check = Check;
            Result.Status = TEXT("passed");
            Result.Unit = TEXT("cm");
        }
    }
    return Results;
}

FString JJAnimReviewTargets::TargetLine(const FJJReviewTargets& Targets)
{
    TArray<FString> Labels;
    for (const auto& Box : Targets.Boxes)
    {
        FString Anchor = TEXT("바닥");
        if (Box.Anchor.Kind != TEXT("floor"))
        {
            Anchor = Box.Anchor.Socket.ToString();
            if (Box.Anchor.Kind == TEXT("partner"))
            {
                Anchor = Box.Anchor.Partner + TEXT(".") + Anchor;
            }
            if (Box.Anchor.Kind == TEXT("weapon"))
            {
                FString Mesh = Box.Anchor.WeaponMesh;
                int32 Dot;
                if (Mesh.FindLastChar(TEXT('.'), Dot))
                {
                    Mesh = Mesh.Mid(Dot + 1);
                }
                Anchor += TEXT(" → ") + Mesh;
                if (!Box.Anchor.WeaponSocket.IsNone())
                {
                    Anchor += TEXT(".") + Box.Anchor.WeaponSocket.ToString();
                }
            }
        }
        Labels.Add(Box.Name + TEXT("(") + Anchor + TEXT(")"));
    }
    for (const auto& Partner : Targets.Partners)
    {
        FString Animation = Partner.Animation;
        int32 Dot;
        if (Animation.FindLastChar(TEXT('.'), Dot))
        {
            Animation = Animation.Mid(Dot + 1);
        }
        if (Animation.IsEmpty())
        {
            Animation = TEXT("기본 자세");
        }
        FString Alignment = TEXT("시작 위치");
        if (Partner.Align == TEXT("attach_me"))
        {
            Alignment = TEXT("나를 ") + Partner.Socket.ToString() + TEXT("에 붙임");
        }
        else if (Partner.Align == TEXT("attach_to_me"))
        {
            Alignment = TEXT("내 ") + Partner.Socket.ToString() + TEXT("에 붙음");
        }
        if (Partner.Align != TEXT("offset") && Partner.bPositionOnly)
        {
            Alignment += TEXT(", 위치만");
        }
        Labels.Add(Partner.Name + TEXT("(") + Animation + TEXT(", ") + Alignment + TEXT(")"));
    }
    return Labels.IsEmpty() ? FString() : TEXT("대상: ") + FString::Join(Labels, TEXT(", "));
}

TArray<FVector> JJAnimReviewTargets::Corners(const FTransform& Transform, const FVector& Size)
{
    TArray<FVector> Result;
    for (int32 I = 0; I < 8; ++I)
    {
        const FVector Sign(I & 1 ? 1 : -1, I & 2 ? 1 : -1, I & 4 ? 1 : -1);
        Result.Add(Transform.TransformPositionNoScale(Sign * Size * 0.5));
    }
    return Result;
}
