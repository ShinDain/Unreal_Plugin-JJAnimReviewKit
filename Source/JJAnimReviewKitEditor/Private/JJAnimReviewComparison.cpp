#include "JJAnimReviewComparison.h"

#include "JJAnimReviewModel.h"
#include "JJAnimReviewFindings.h"

#include <initializer_list>

FTransform JJAnimReviewComparison::AtTime(const FJJReviewPoseData& Pose, int32 Bone, double Time)
{
    if (Pose.Samples.IsEmpty() || !Pose.BoneNames.IsValidIndex(Bone))
    {
        return FTransform::Identity;
    }
    int32 Low = 0;
    int32 High = Pose.Samples.Num() - 1;
    while (Low < High)
    {
        const int32 Mid = (Low + High) / 2;
        if (Pose.Samples[Mid].TimeSeconds < Time)
        {
            Low = Mid + 1;
        }
        else
        {
            High = Mid;
        }
    }
    const int32 A = FMath::Max(0, Low - 1);
    const auto& First = Pose.Samples[A];
    const auto& Last = Pose.Samples[Low];
    if (!First.ComponentTransforms.IsValidIndex(Bone) || !Last.ComponentTransforms.IsValidIndex(Bone))
    {
        return FTransform::Identity;
    }
    const double Dt = Last.TimeSeconds - First.TimeSeconds;
    const double Alpha = Dt > 0 ? FMath::Clamp((Time - First.TimeSeconds) / Dt, 0.0, 1.0) : 0;
    FTransform Result;
    Result.Blend(First.ComponentTransforms[Bone].ToTransform(), Last.ComponentTransforms[Bone].ToTransform(), Alpha);
    return Result;
}

namespace JJAnimReviewComparisonPrivate
{
    FQuat ParentRotation(const FJJReviewPoseSample& Sample, int32 Bone, int32 Parent)
    {
        const FQuat Rotation = Sample.ComponentTransforms[Bone].ToTransform().GetRotation();
        if (Parent == INDEX_NONE)
        {
            return Rotation;
        }
        return Sample.ComponentTransforms[Parent].ToTransform().GetRotation().Inverse() * Rotation;
    }

    bool StartsWithAny(const FString& Bone, std::initializer_list<const TCHAR*> Prefixes)
    {
        for (const TCHAR* Prefix : Prefixes)
        {
            if (Bone.StartsWith(Prefix))
            {
                return true;
            }
        }
        return false;
    }

    double Score(double Cm, double Degrees)
    {
        return FMath::Max(Cm, Degrees / 3.0);
    }
}

FName JJAnimReviewComparison::Part(FName BoneName)
{
    using namespace JJAnimReviewComparisonPrivate;
    const FString Bone = BoneName.ToString();
    if (Bone.StartsWith(TEXT("weapon")))
    {
        return TEXT("무기");
    }
    if (StartsWithAny(Bone, { TEXT("head"), TEXT("neck") }))
    {
        return TEXT("머리");
    }
    if (StartsWithAny(Bone, { TEXT("pelvis"), TEXT("spine") }))
    {
        return TEXT("몸통");
    }
    if (Bone == TEXT("root"))
    {
        return TEXT("이동");
    }

    const bool bLeft = Bone.EndsWith(TEXT("_l"));
    if (bLeft || Bone.EndsWith(TEXT("_r")))
    {
        if (StartsWithAny(Bone, { TEXT("thumb"), TEXT("index"), TEXT("middle"), TEXT("ring"), TEXT("pinky") }))
        {
            return bLeft ? FName(TEXT("왼손가락")) : FName(TEXT("오른손가락"));
        }
        if (StartsWithAny(Bone, { TEXT("clavicle"), TEXT("upperarm"), TEXT("lowerarm"), TEXT("hand") }))
        {
            return bLeft ? FName(TEXT("왼팔")) : FName(TEXT("오른팔"));
        }
        if (StartsWithAny(Bone, { TEXT("thigh"), TEXT("calf"), TEXT("foot"), TEXT("ball") }))
        {
            return bLeft ? FName(TEXT("왼다리")) : FName(TEXT("오른다리"));
        }
    }
    return TEXT("기타");
}

FJJReviewComparison JJAnimReviewComparison::Compare(const FJJReviewPoseData& Current,
    const FJJReviewPoseData& Previous, const TArray<FString>& IgnoredBones)
{
    using namespace JJAnimReviewComparisonPrivate;
    FJJReviewComparison Result;
    FString Id;
    FString Error;
    if (!JJAnimReviewModel::ComputeContentId(Current, Id, Error)
        || !JJAnimReviewModel::ComputeContentId(Previous, Id, Error))
    {
        Result.Warnings.Add(TEXT("Comparison input invalid: ") + Error);
        return Result;
    }
    if (Current.BoneNames != Previous.BoneNames || Current.ParentIndices != Previous.ParentIndices)
    {
        Result.Warnings.Add(TEXT("Comparison skipped: bone names/order/hierarchy changed."));
        return Result;
    }
    if (!FMath::IsNearlyEqual(Current.DurationSeconds, Previous.DurationSeconds, 1.e-6))
    {
        Result.Warnings.Add(FString::Printf(
            TEXT("Take durations differ: 길이 %.2f→%.2f초. 같은 시각끼리 비교했으므로 시간이 밀린 만큼도 차이로 나온다."),
            Previous.DurationSeconds, Current.DurationSeconds));
    }

    TArray<FName> Parts;
    TArray<int32> PartByBone;
    PartByBone.Init(INDEX_NONE, Current.BoneNames.Num());
    for (int32 Bone = 0; Bone < Current.BoneNames.Num(); ++Bone)
    {
        const FName Name = Current.BoneNames[Bone];
        if (!Name.ToString().Contains(TEXT("twist")) && !JJAnimReviewFindings::IsIgnoredBone(Name, IgnoredBones))
        {
            PartByBone[Bone] = Parts.AddUnique(Part(Name));
        }
    }

    TArray<FJJReviewTakeDifference> Differences;
    Differences.SetNum(Parts.Num());
    for (int32 Index = 0; Index < Parts.Num(); ++Index)
    {
        Differences[Index].Part = Parts[Index].ToString();
        Differences[Index].StartFrame = INDEX_NONE;
    }

    int32 High = 0;
    for (const FJJReviewPoseSample& Sample : Current.Samples)
    {
        while (High < Previous.Samples.Num() - 1 && Previous.Samples[High].TimeSeconds < Sample.TimeSeconds)
        {
            ++High;
        }
        const FJJReviewPoseSample& A = Previous.Samples[FMath::Max(0, High - 1)];
        const FJJReviewPoseSample& B = Previous.Samples[High];
        const double DeltaTime = B.TimeSeconds - A.TimeSeconds;
        const double Alpha = DeltaTime > 0 ? FMath::Clamp((Sample.TimeSeconds - A.TimeSeconds) / DeltaTime, 0.0, 1.0) : 0.0;
        TArray<FJJReviewTakeDifference> Peaks;
        Peaks.SetNum(Parts.Num());
        for (int32 Bone = 0; Bone < PartByBone.Num(); ++Bone)
        {
            const int32 PartIndex = PartByBone[Bone];
            if (PartIndex == INDEX_NONE)
            {
                continue;
            }

            const FVector Position = FMath::Lerp(A.ComponentTransforms[Bone].ToTransform().GetLocation(),
                B.ComponentTransforms[Bone].ToTransform().GetLocation(), Alpha);
            const double Cm = FVector::Distance(Position, Sample.ComponentTransforms[Bone].ToTransform().GetLocation());
            const int32 Parent = Current.ParentIndices[Bone];
            const FQuat PreviousRotation = FQuat::FastLerp(ParentRotation(A, Bone, Parent),
                ParentRotation(B, Bone, Parent), Alpha).GetNormalized();
            const FQuat CurrentRotation = ParentRotation(Sample, Bone, Parent);
            const double Dot = FMath::Min(1.0, FMath::Abs(CurrentRotation | PreviousRotation));
            const double Degrees = FMath::RadiansToDegrees(2.0 * FMath::Acos(Dot));
            FJJReviewTakeDifference& Peak = Peaks[PartIndex];
            if (Score(Cm, Degrees) >= Score(Peak.MoveCm, Peak.RotationDegrees))
            {
                Peak.Bone = Current.BoneNames[Bone];
            }
            Peak.MoveCm = FMath::Max(Peak.MoveCm, Cm);
            Peak.RotationDegrees = FMath::Max(Peak.RotationDegrees, Degrees);
        }

        for (int32 Index = 0; Index < Parts.Num(); ++Index)
        {
            const FJJReviewTakeDifference& Peak = Peaks[Index];
            const double Severity = Score(Peak.MoveCm, Peak.RotationDegrees);
            if (Severity <= 1.0)
            {
                continue;
            }

            FJJReviewTakeDifference& Difference = Differences[Index];
            if (Difference.StartFrame == INDEX_NONE)
            {
                Difference.StartFrame = Sample.SourceFrame;
            }
            Difference.EndFrame = Sample.SourceFrame;
            if (Severity >= Score(Difference.MoveCm, Difference.RotationDegrees))
            {
                Difference.Bone = Peak.Bone;
                Difference.Frame = Sample.SourceFrame;
            }
            Difference.MoveCm = FMath::Max(Difference.MoveCm, Peak.MoveCm);
            Difference.RotationDegrees = FMath::Max(Difference.RotationDegrees, Peak.RotationDegrees);
        }
    }

    Differences.RemoveAll([](const FJJReviewTakeDifference& Difference)
    {
        return Difference.StartFrame == INDEX_NONE;
    });
    Differences.StableSort([](const FJJReviewTakeDifference& A, const FJJReviewTakeDifference& B)
    {
        return Score(A.MoveCm, A.RotationDegrees) > Score(B.MoveCm, B.RotationDegrees);
    });
    Result.Differences = MoveTemp(Differences);
    return Result;
}
