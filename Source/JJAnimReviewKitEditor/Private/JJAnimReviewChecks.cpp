#include "JJAnimReviewChecks.h"
#include "JJAnimReviewWeapons.h"
#include "JJAnimReviewBodySpeed.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewFindings.h"
#include "JJAnimReviewJointRange.h"

namespace JJAnimReviewChecksPrivate
{
    constexpr double ArmDistanceMultiplier = 2.0;
    constexpr double WarningThresholdFraction = 0.5;

    FTransform Bone(const FJJReviewPoseSample& Sample, int32 Index)
    {
        return Sample.ComponentTransforms[Index].ToTransform();
    }

    double Angle(const FQuat& A, const FQuat& B)
    {
        return FMath::RadiansToDegrees(A.AngularDistance(B));
    }

    int32 Add(TArray<FJJReviewCheckResult>& Results, const FString& Check, const FString& Status,
        FName Name, int32 Start, int32 End, double Value, double Limit,
        const FString& Unit, const FString& Message, int32 PreviousJointIndex = INDEX_NONE)
    {
        const int32 PreviousIndex = Check == TEXT("joint_limits") ? PreviousJointIndex : Results.Num() - 1;
        const bool bExactRange = Check == TEXT("pop") || Check == TEXT("pop_distance")
            || Check == TEXT("root_discontinuity") || Check == TEXT("limb_flip")
            || Check == TEXT("joint_range") || Check == TEXT("body_speed") || Check == TEXT("arm_still");
        if (!bExactRange && Results.IsValidIndex(PreviousIndex))
        {
            FJJReviewCheckResult& Last = Results[PreviousIndex];
            const int32 AxisEnd = Message.Find(TEXT(" angle="));
            const bool bSameJointAxis = Check == TEXT("joint_limits") && AxisEnd != INDEX_NONE
                && Last.Message.Left(AxisEnd) == Message.Left(AxisEnd);
            if (Last.Check == Check && Last.Status == Status && Last.Bone == Name
                && Last.Unit == Unit && Last.EndFrame + 1 >= Start
                && (Last.Message == Message || bSameJointAxis))
            {
                Last.EndFrame = FMath::Max(End, Last.EndFrame);
                if (bSameJointAxis && Value > Last.Measured)
                {
                    Last.Message = Message;
                }
                Last.Measured = FMath::Max(Value, Last.Measured);
                return PreviousIndex;
            }
        }

        FJJReviewCheckResult Result;
        Result.Check = Check;
        Result.Status = Status;
        Result.Bone = Name;
        Result.StartFrame = Start;
        Result.EndFrame = End;
        Result.Measured = Value;
        Result.Threshold = Limit;
        Result.Unit = Unit;
        Result.Message = Message;
        return Results.Add(MoveTemp(Result));
    }

    void ReportJointRange(TArray<FJJReviewCheckResult>& Results, const FJJReviewPoseData& Pose, const FString& Key,
        const FJJReviewCheckSettings& Setting, const JJAnimReviewJointRange::FJoint& Joint, bool bUpper)
    {
        constexpr double HoldSeconds = 1.0 / 30.0 - 0.0001;
        const double WarningSlack = (Joint.bTightSlack ? 10.0 : 20.0) + Setting.Threshold;
        const double FailureSlack = (Joint.bTightSlack ? 25.0 : 35.0) + Setting.Threshold;
        const int32 Bound = bUpper ? Joint.Maximum : Joint.Minimum;
        const double Sign = bUpper ? 1.0 : -1.0;
        TArray<double> Excesses;
        Excesses.Reserve(Joint.Angles.Num());
        for (double Angle : Joint.Angles)
        {
            Excesses.Add((Angle - Bound) * Sign);
        }

        TArray<int32> MinimumCandidates;
        for (int32 First = 0; First < Excesses.Num();)
        {
            if (Excesses[First] <= WarningSlack)
            {
                ++First;
                continue;
            }
            int32 Last = First;
            while (Last + 1 < Excesses.Num() && Excesses[Last + 1] > WarningSlack)
            {
                ++Last;
            }

            // For each start, extend to the earliest end that meets the hold time.
            // A monotonic queue gives that window's minimum without rescanning.
            MinimumCandidates.Reset();
            int32 Head = 0;
            int32 End = First - 1;
            int32 Peak = INDEX_NONE;
            double Best = 0.0;
            for (int32 Start = First; Start <= Last; ++Start)
            {
                while (Head < MinimumCandidates.Num() && MinimumCandidates[Head] < Start)
                {
                    ++Head;
                }
                const double StartTime = Pose.Samples[Start].TimeSeconds;
                while (End < Last && (End < Start || Pose.Samples[End].TimeSeconds - StartTime < HoldSeconds))
                {
                    ++End;
                    while (Head < MinimumCandidates.Num() && Excesses[MinimumCandidates.Last()] >= Excesses[End])
                    {
                        MinimumCandidates.Pop(EAllowShrinking::No);
                    }
                    MinimumCandidates.Add(End);
                }
                if (Pose.Samples[End].TimeSeconds - StartTime < HoldSeconds)
                {
                    break;
                }

                const double Sustained = Excesses[MinimumCandidates[Head]];
                if (Sustained > Best)
                {
                    Best = Sustained;
                    Peak = Start;
                }
            }
            if (Peak != INDEX_NONE)
            {
                const bool bBeyondFailure = Best > FailureSlack;
                const FString Axis = JJAnimReviewJointRange::DescribeDirection(Joint, bUpper);
                const FString Message = FString::Printf(TEXT("%s | 실제 %.3f도, 가장 심한 프레임 %df"),
                    *Axis, Bound + Sign * Best, Pose.Samples[Peak].SourceFrame);
                Add(Results, Key, bBeyondFailure ? Setting.Severity : TEXT("warning"), Joint.Bone,
                    Pose.Samples[First].SourceFrame, Pose.Samples[Last].SourceFrame, Best,
                    bBeyondFailure ? FailureSlack : WarningSlack, TEXT("deg"), Message);
            }
            First = Last + 1;
        }
    }

    FString MeasureJointRangeOrSkip(const FJJReviewPoseData& Pose,
        const FJJReviewProfileSettings& Profile, const FJJReviewCheckContext& Context,
        int32 Count, TArray<JJAnimReviewJointRange::FJoint>& Joints)
    {
        if (Context.JointStandard == TEXT("none"))
        {
            return TEXT("No joint standard selected");
        }
        if (Profile.ForwardYawOffset != 90.0)
        {
            return TEXT("Joint range requires ForwardYawOffset = 90 degrees");
        }

        return JJAnimReviewJointRange::Measure(Pose, Count, Context.JointStandard, Context.ReferencePose, Joints);
    }

    void EvaluateJointRange(TArray<FJJReviewCheckResult>& Results, const FJJReviewPoseData& Pose,
        const FJJReviewProfileSettings& Profile, const FJJReviewCheckContext& Context,
        const FString& Key, const FJJReviewCheckSettings& Setting, int32 Count)
    {
        TArray<JJAnimReviewJointRange::FJoint> Joints;
        const FString SkipReason = MeasureJointRangeOrSkip(Pose, Profile, Context, Count, Joints);
        if (!SkipReason.IsEmpty())
        {
            Add(Results, Key, TEXT("skipped"), NAME_None, 0, 0, 0, Setting.Threshold, TEXT("deg"), SkipReason);
            return;
        }

        for (const auto& Joint : Joints)
        {
            if (JJAnimReviewFindings::IsIgnoredBone(Joint.Bone, Profile.IgnoredBones))
            {
                continue;
            }
            if (Joint.LowDirection)
            {
                ReportJointRange(Results, Pose, Key, Setting, Joint, false);
            }
            ReportJointRange(Results, Pose, Key, Setting, Joint, true);
        }
    }

    void EvaluateBodySpeed(TArray<FJJReviewCheckResult>& Results, const FJJReviewPoseData& Pose,
        const FJJReviewProfileSettings& Profile, const FJJReviewCheckContext& Context,
        const FString& Key, const FJJReviewCheckSettings& Setting, int32 Count)
    {
        TArray<JJAnimReviewJointRange::FJoint> ReferenceJoints;
        const FString SkipReason = MeasureJointRangeOrSkip(Pose, Profile, Context, 0, ReferenceJoints);
        if (!SkipReason.IsEmpty())
        {
            Add(Results, Key, TEXT("skipped"), NAME_None, 0, 0, 0, Setting.Threshold, TEXT("%"), SkipReason);
            return;
        }

        const TArray<JJAnimReviewBodySpeed::FPeak> Peaks = JJAnimReviewBodySpeed::FindPeaks(Pose, Count, Context.JointStandard);
        if (Peaks.IsEmpty())
        {
            Add(Results, Key, TEXT("skipped"), NAME_None, 0, 0, 0, Setting.Threshold, TEXT("%"),
                TEXT("No sample window spans 1/15 second (with 0.0001 second tolerance)"));
            return;
        }

        const double WarningThreshold = 150.0 + Setting.Threshold;
        const double FailureThreshold = 200.0 + Setting.Threshold;
        for (const JJAnimReviewBodySpeed::FPeak& Peak : Peaks)
        {
            const double Percent = Peak.Speed / Peak.Limit * 100.0;
            if (Percent <= WarningThreshold || JJAnimReviewFindings::IsIgnoredBone(Peak.Bone, Profile.IgnoredBones))
            {
                continue;
            }

            const bool bBeyondFailure = Peak.bCanFail && Percent > FailureThreshold;
            const int32 LimitDecimals = Peak.Limit == FMath::FloorToDouble(Peak.Limit) ? 0 : 1;
            const FString Message = FString::Printf(TEXT("%s 속도(기준 %.*f%s) | 실제 %.*f%s"),
                Peak.PartName, LimitDecimals, Peak.Limit, Peak.Unit, Peak.bLinear ? 1 : 0, Peak.Speed, Peak.Unit);
            Add(Results, Key, bBeyondFailure ? Setting.Severity : TEXT("warning"), Peak.Bone,
                Pose.Samples[Peak.StartSample].SourceFrame, Pose.Samples[Peak.EndSample].SourceFrame,
                Percent, bBeyondFailure ? FailureThreshold : WarningThreshold, TEXT("%"), Message);
        }
    }

    double VectorAngle(const FVector& A, const FVector& B)
    {
        return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(A.GetSafeNormal() | B.GetSafeNormal(), -1.0, 1.0)));
    }

    void EvaluateArmStill(TArray<FJJReviewCheckResult>& Results, const FJJReviewPoseData& Pose,
        const FJJReviewProfileSettings& Profile, const FString& Key, const FJJReviewCheckSettings& Setting, int32 Count)
    {
        constexpr double WindowSeconds = 0.4 - 0.0001;
        constexpr double ArmLimit = 5.0;
        // A63: component-space rotations already include the sampled root.
        const int32 Spine = Pose.BoneNames.IndexOfByKey(FName(TEXT("spine_05")));
        auto Skip = [&](const TCHAR* Reason)
        {
            Add(Results, Key, TEXT("skipped"), NAME_None, 0, 0, 0, Setting.Threshold, TEXT("deg"), Reason);
        };
        if (Spine == INDEX_NONE)
        {
            Skip(TEXT("Missing spine_05"));
            return;
        }
        if (Count < 2 || Pose.Samples[Count - 1].TimeSeconds - Pose.Samples[0].TimeSeconds < WindowSeconds)
        {
            Skip(TEXT("No complete 0.4 second window"));
            return;
        }

        TArray<FQuat> ChestRotations;
        TArray<double> BodyTurn;
        ChestRotations.Reserve(Count);
        BodyTurn.Reserve(Count);
        BodyTurn.Add(0.0);
        for (int32 Index = 0; Index < Count; ++Index)
        {
            ChestRotations.Add(Bone(Pose.Samples[Index], Spine).GetRotation());
            if (Index > 0)
            {
                BodyTurn.Add(BodyTurn.Last() + Angle(ChestRotations[Index - 1], ChestRotations[Index]));
            }
        }

        const TCHAR* Chains[][3] =
        {
            { TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l") },
            { TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r") }
        };
        bool bFoundArm = false;
        bool bCheckedArm = false;
        for (const auto& Chain : Chains)
        {
            const FName UpperName(Chain[0]);
            const int32 Upper = Pose.BoneNames.IndexOfByKey(UpperName);
            const int32 Lower = Pose.BoneNames.IndexOfByKey(FName(Chain[1]));
            const int32 Hand = Pose.BoneNames.IndexOfByKey(FName(Chain[2]));
            if (Upper == INDEX_NONE || Lower == INDEX_NONE || Hand == INDEX_NONE)
            {
                continue;
            }
            bFoundArm = true;
            if (JJAnimReviewFindings::IsIgnoredBone(UpperName, Profile.IgnoredBones))
            {
                continue;
            }
            bCheckedArm = true;

            TArray<double> ArmMotion;
            ArmMotion.Reserve(Count);
            ArmMotion.Add(0.0);
            FVector PriorUpper = FVector::ZeroVector;
            FVector PriorLower = FVector::ZeroVector;
            for (int32 Index = 0; Index < Count; ++Index)
            {
                const FJJReviewPoseSample& Sample = Pose.Samples[Index];
                const FVector Elbow = Bone(Sample, Lower).GetLocation();
                const FQuat& Rotation = ChestRotations[Index];
                const FVector UpperDirection = Rotation.UnrotateVector((Elbow - Bone(Sample, Upper).GetLocation()).GetSafeNormal());
                const FVector LowerDirection = Rotation.UnrotateVector((Bone(Sample, Hand).GetLocation() - Elbow).GetSafeNormal());
                if (Index > 0)
                {
                    const double Motion = FMath::Max(VectorAngle(PriorUpper, UpperDirection), VectorAngle(PriorLower, LowerDirection));
                    ArmMotion.Add(ArmMotion.Last() + Motion);
                }
                PriorUpper = UpperDirection;
                PriorLower = LowerDirection;
            }

            int32 RangeStart = INDEX_NONE;
            int32 RangeEnd = INDEX_NONE;
            double PeakBody = 0.0;
            double ArmAtPeak = 0.0;
            auto ReportRange = [&]()
            {
                if (RangeStart != INDEX_NONE)
                {
                    Add(Results, Key, Setting.Severity, UpperName, Pose.Samples[RangeStart].SourceFrame,
                        Pose.Samples[RangeEnd].SourceFrame, PeakBody, Setting.Threshold, TEXT("deg"),
                        FString::Printf(TEXT("몸이 도는 동안 팔이 멈춤 | 몸 %.0f도, 팔 %.1f도"), PeakBody, ArmAtPeak));
                }
            };
            int32 End = 0;
            for (int32 Start = 0; Start < Count; ++Start)
            {
                End = FMath::Max(End, Start);
                while (End < Count && Pose.Samples[End].TimeSeconds - Pose.Samples[Start].TimeSeconds < WindowSeconds)
                {
                    ++End;
                }
                if (End == Count)
                {
                    break;
                }
                const double Body = BodyTurn[End] - BodyTurn[Start];
                const double Arm = ArmMotion[End] - ArmMotion[Start];
                if (Body <= Setting.Threshold || Arm > ArmLimit)
                {
                    continue;
                }
                if (Start > RangeEnd)
                {
                    ReportRange();
                    RangeStart = Start;
                    PeakBody = Body;
                    ArmAtPeak = Arm;
                }
                else if (Body > PeakBody)
                {
                    PeakBody = Body;
                    ArmAtPeak = Arm;
                }
                RangeEnd = End;
            }
            ReportRange();
        }
        if (!bCheckedArm)
        {
            Skip(bFoundArm ? TEXT("All available arms are ignored") : TEXT("No complete arm chain"));
        }
    }

    double IntervalScale(const FJJReviewPoseData& Pose, int32 Index, double TargetInterval)
    {
        const double Delta = Pose.Samples[Index + 1].TimeSeconds - Pose.Samples[Index].TimeSeconds;
        const double SourceInterval = static_cast<double>(Pose.RateDenominator) / Pose.RateNumerator;
        if (Delta <= 0 || (Index + 1 == Pose.Samples.Num() - 1 && Delta < SourceInterval * 0.5))
        {
            return 0;
        }
        return TargetInterval / Delta;
    }

    void ReportExcess(TArray<FJJReviewCheckResult>& Results, const FJJReviewPoseData& Pose,
        const FString& Key, const FJJReviewCheckSettings& Setting, FName Name,
        int32 Index, bool bReturning, double Value, double Limit, const FString& Unit)
    {
        const int32 First = Pose.Samples[Index + (bReturning ? 1 : 0)].SourceFrame;
        const int32 Last = Pose.Samples[Index + 1].SourceFrame;
        if (Value > Limit)
        {
            Add(Results, Key, Setting.Severity, Name, First, Last, Value, Limit, Unit, TEXT(""));
        }
        else if (Key != TEXT("root_discontinuity") && Value > Limit * WarningThresholdFraction)
        {
            Add(Results, Key, TEXT("warning"), Name, First, Last, Value,
                Limit * WarningThresholdFraction, Unit, TEXT(""));
        }
    }

    TArray<bool> ArmBones(const FJJReviewPoseData& Pose, const FJJReviewCheckContext& Context)
    {
        TArray<bool> Result;
        Result.Init(false, Pose.BoneNames.Num());
        for (const FJJReviewLimb& Limb : Context.Limbs)
        {
            if (Limb.Upper == TEXT("upperarm_l") || Limb.Upper == TEXT("upperarm_r"))
            {
                const int32 Upper = Pose.BoneNames.IndexOfByKey(Limb.Upper);
                if (Result.IsValidIndex(Upper))
                {
                    Result[Upper] = true;
                }
            }
        }
        for (int32 Index = 0; Index < Result.Num(); ++Index)
        {
            const int32 Parent = Pose.ParentIndices[Index];
            if (Parent >= 0 && Parent < Index && Result[Parent])
            {
                Result[Index] = true;
            }
        }
        return Result;
    }

    void EvaluateVectorPops(TArray<FJJReviewCheckResult>& Results, const FJJReviewPoseData& Pose,
        const FJJReviewProfileSettings& Profile, const FJJReviewCheckContext& Context,
        const FString& Key, const FJJReviewCheckSettings& Setting, int32 Count)
    {
        const bool bRoot = Key == TEXT("root_discontinuity");
        const bool bRotation = Key == TEXT("pop");
        const TArray<bool> Arms = Key == TEXT("pop_distance") ? ArmBones(Pose, Context) : TArray<bool>();
        const double SourceInterval = static_cast<double>(Pose.RateDenominator) / Pose.RateNumerator;
        const FString Unit = bRotation ? TEXT("deg") : TEXT("cm");
        const int32 BoneCount = bRoot ? 1 : Pose.BoneNames.Num();
        for (int32 B = 0; B < BoneCount; ++B)
        {
            const FName Name = Pose.BoneNames[B];
            if (!bRoot && JJAnimReviewFindings::IsIgnoredBone(Name, Profile.IgnoredBones))
            {
                continue;
            }
            const double Limit = Setting.Threshold * (Arms.IsValidIndex(B) && Arms[B] ? ArmDistanceMultiplier : 1.0);
            TArray<TOptional<FVector>> Changes;
            Changes.SetNum(Count - 1);
            for (int32 Index = 0; Index < Changes.Num(); ++Index)
            {
                const double Scale = IntervalScale(Pose, Index, SourceInterval);
                if (Scale <= 0)
                {
                    continue;
                }
                const FJJReviewPoseSample& First = Pose.Samples[Index];
                const FJJReviewPoseSample& Last = Pose.Samples[Index + 1];
                const FTransform A = bRoot ? First.RootMotion.ToTransform() : Bone(First, B);
                const FTransform Z = bRoot ? Last.RootMotion.ToTransform() : Bone(Last, B);
                if (bRotation)
                {
                    FQuat Delta = Z.GetRotation() * A.GetRotation().Inverse();
                    Delta.EnforceShortestArcWith(FQuat::Identity);
                    Changes[Index] = Delta.GetRotationAxis() * (FMath::RadiansToDegrees(Delta.GetAngle()) * Scale);
                }
                else
                {
                    Changes[Index] = (Z.GetTranslation() - A.GetTranslation()) * Scale;
                }
            }

            auto ChangeAt = [&](int32 Index) -> const FVector*
            {
                if (Changes.IsValidIndex(Index) && Changes[Index].IsSet())
                {
                    return &Changes[Index].GetValue();
                }
                return nullptr;
            };
            for (int32 Index = 0; Index < Changes.Num(); ++Index)
            {
                const FVector* Current = ChangeAt(Index);
                if (!Current)
                {
                    continue;
                }
                const FVector* Prior = ChangeAt(Index - 1);
                const FVector* Next = ChangeAt(Index + 1);
                const FVector* After = ChangeAt(Index + 2);
                const FVector BeforeChange = Prior ? *Prior : FVector::ZeroVector;
                const FVector NextChange = Next ? *Next : FVector::ZeroVector;
                const double BeforeSize = BeforeChange.Size();
                const double NextSize = NextChange.Size();
                double Remaining = 0;
                if (Prior || Next)
                {
                    const FVector Average = (BeforeChange + NextChange) / ((Prior && Next) ? 2.0 : 1.0);
                    Remaining = (*Current - Average).Size() - FMath::Max(BeforeSize, NextSize);
                }
                double Returning = 0;
                if (Next && (Prior || After))
                {
                    const double AfterSize = After ? After->Size() : 0;
                    Returning = (*Current - *Next).Size() * 0.5 - FMath::Max(BeforeSize, AfterSize);
                }
                ReportExcess(Results, Pose, Key, Setting, Name, Index, Returning >= Remaining,
                    FMath::Max(Remaining, Returning), Limit, Unit);
            }
        }
    }

    struct FLimbSample
    {
        double Bend = 0;
        FVector LocalNormal = FVector::ZeroVector;
        FVector Axis = FVector::ZeroVector;
        FVector Pole = FVector::ZeroVector;
    };

    FLimbSample LimbSample(const FJJReviewPoseSample& Sample, int32 Upper, int32 Middle, int32 End, int32 Trunk)
    {
        const FTransform Joint = Bone(Sample, Middle);
        const FVector U = Joint.GetLocation() - Bone(Sample, Upper).GetLocation();
        const FVector V = Bone(Sample, End).GetLocation() - Joint.GetLocation();

        FLimbSample Result;
        Result.Bend = JJAnimReviewChecks::BendDegrees(U, V);
        Result.LocalNormal = Joint.InverseTransformVectorNoScale(FVector::CrossProduct(U, V).GetSafeNormal());
        FVector AxisUpper = U;
        FVector AxisLower = V;
        if (Trunk != INDEX_NONE)
        {
            const FQuat Rotation = Bone(Sample, Trunk).GetRotation();
            AxisUpper = Rotation.UnrotateVector(U);
            AxisLower = Rotation.UnrotateVector(V);
        }
        Result.Axis = (AxisUpper + AxisLower).GetSafeNormal();
        Result.Pole = (AxisUpper - Result.Axis * (AxisUpper | Result.Axis)).GetSafeNormal();
        return Result;
    }

    double LimbTurn(const FLimbSample& Prior, const FLimbSample& Sample)
    {
        const FQuat Transport = FQuat::FindBetweenNormals(Prior.Axis, Sample.Axis);
        return VectorAngle(Transport.RotateVector(Prior.Pole), Sample.Pole);
    }

    void EvaluateLimbFlips(TArray<FJJReviewCheckResult>& Results, const FJJReviewPoseData& Pose,
        const TArray<FLimbSample>& Samples, const FString& Key, const FJJReviewCheckSettings& Setting, FName Middle)
    {
        TArray<double> Changes;
        Changes.Init(0, Samples.Num() - 1);
        for (int32 Index = 0; Index < Changes.Num(); ++Index)
        {
            const FLimbSample& Prior = Samples[Index];
            const FLimbSample& Sample = Samples[Index + 1];
            const double Scale = IntervalScale(Pose, Index, 1.0 / 30.0);
            if (Scale <= 0 || Sample.Bend <= 20 || Prior.Bend <= 20 || Sample.Axis.IsNearlyZero()
                || Prior.Axis.IsNearlyZero() || Sample.Pole.IsNearlyZero() || Prior.Pole.IsNearlyZero())
            {
                continue;
            }
            Changes[Index] = LimbTurn(Prior, Sample) * Scale;
        }

        auto ChangeAt = [&](int32 Index)
        {
            return Changes.IsValidIndex(Index) ? Changes[Index] : 0.0;
        };
        for (int32 Index = 0; Index < Changes.Num(); ++Index)
        {
            const double Before = ChangeAt(Index - 1);
            const double Current = Changes[Index];
            const double Next = ChangeAt(Index + 1);
            const double Remaining = Current - FMath::Max(Before, Next);
            double Returning = 0;
            if (Current > 0 && Next > 0)
            {
                const double Delta = Pose.Samples[Index + 2].TimeSeconds - Pose.Samples[Index].TimeSeconds;
                // Compare the two-step turn using the average interval, then halve it.
                const double NetHalf = LimbTurn(Samples[Index], Samples[Index + 2]) / (30.0 * Delta);
                Returning = FMath::Min(Current, Next) - FMath::Max3(Before, ChangeAt(Index + 2), NetHalf);
            }
            ReportExcess(Results, Pose, Key, Setting, Middle, Index, Returning >= Remaining,
                FMath::Max(Remaining, Returning), Setting.Threshold, TEXT("deg"));
        }
    }

    void EvaluateLimbs(TArray<FJJReviewCheckResult>& Results, const FJJReviewPoseData& Pose,
        const FJJReviewProfileSettings& Profile, const FJJReviewCheckContext& Context,
        const FString& Key, const FJJReviewCheckSettings& Setting, int32 Count)
    {
        const bool bDirection = Key == TEXT("limb_direction");
        const int32 Chest = Pose.BoneNames.IndexOfByKey(FName(TEXT("spine_05")));
        const int32 Pelvis = Pose.BoneNames.IndexOfByKey(FName(TEXT("pelvis")));
        bool bFound = false;
        bool bUsable = false;
        bool bUnignored = false;
        for (const FJJReviewLimb& Limb : Context.Limbs)
        {
            const int32 Upper = Pose.BoneNames.IndexOfByKey(Limb.Upper);
            const int32 Middle = Pose.BoneNames.IndexOfByKey(Limb.Middle);
            const int32 End = Pose.BoneNames.IndexOfByKey(Limb.End);
            if (Upper == INDEX_NONE || Middle == INDEX_NONE || End == INDEX_NONE)
            {
                continue;
            }
            bFound = true;
            if (JJAnimReviewFindings::IsIgnoredBone(Limb.Middle, Profile.IgnoredBones))
            {
                continue;
            }
            bUnignored = true;
            if (bDirection && (Limb.ReferenceBendDegrees < 2 || Limb.Axis.IsNearlyZero()))
            {
                continue;
            }

            int32 Trunk = INDEX_NONE;
            if (!bDirection)
            {
                if (Limb.Upper == FName(TEXT("upperarm_l")) || Limb.Upper == FName(TEXT("upperarm_r")))
                {
                    Trunk = Chest;
                }
                else if (Limb.Upper == FName(TEXT("thigh_l")) || Limb.Upper == FName(TEXT("thigh_r")))
                {
                    Trunk = Pelvis;
                }
            }

            TArray<FLimbSample> Samples;
            Samples.Reserve(Count);
            for (int32 Index = 0; Index < Count; ++Index)
            {
                Samples.Add(LimbSample(Pose.Samples[Index], Upper, Middle, End, Trunk));
            }

            FVector Axis = Limb.Axis;
            if (bDirection && Limb.ReferenceBendDegrees < 15)
            {
                FVector WeightedNormal = FVector::ZeroVector;
                for (const FLimbSample& Sample : Samples)
                {
                    if (Sample.Bend > 10)
                    {
                        WeightedNormal += Sample.LocalNormal * Sample.Bend;
                    }
                }
                if (WeightedNormal.IsNearlyZero())
                {
                    continue;
                }
                if ((WeightedNormal | Axis) < 0)
                {
                    Axis = -Axis;
                }
            }
            bUsable = true;

            if (!bDirection)
            {
                EvaluateLimbFlips(Results, Pose, Samples, Key, Setting, Limb.Middle);
                continue;
            }

            for (int32 Index = 0; Index < Count; ++Index)
            {
                const FLimbSample& Sample = Samples[Index];
                if (Sample.Bend <= 10 || Sample.LocalNormal.IsNearlyZero())
                {
                    continue;
                }
                const double Value = VectorAngle(Sample.LocalNormal, Axis);
                if (!(Sample.Bend > 35 && Value > Setting.Threshold)
                    && !(Value > FMath::Max(Setting.Threshold, 120.0)))
                {
                    continue;
                }

                const int32 Frame = Pose.Samples[Index].SourceFrame;
                Add(Results, Key, Setting.Severity, Limb.Middle, Frame, Frame, Value, Setting.Threshold, TEXT("deg"), TEXT(""));
            }
        }

        if (!bFound)
        {
            Add(Results, Key, TEXT("skipped"), NAME_None, 0, 0, 0, Setting.Threshold, TEXT("deg"), TEXT("팔다리 본 이름을 찾지 못함"));
        }
        else if (bDirection && !bUsable && bUnignored)
        {
            Add(Results, Key, TEXT("skipped"), NAME_None, 0, 0, 0, Setting.Threshold, TEXT("deg"), TEXT("유효한 굽힘 축을 찾지 못함"));
        }
    }

    void EvaluateBodyOverlap(TArray<FJJReviewCheckResult>& Results, const FJJReviewPoseData& Pose,
        const FJJReviewProfileSettings& Profile, const FJJReviewCheckContext& Context,
        const FString& Key, const FJJReviewCheckSettings& Setting, int32 Count)
    {
        bool bFound = false;
        for (const FJJReviewBodyPair& Pair : Context.BodyPairs)
        {
            const int32 First = Pose.BoneNames.IndexOfByKey(Pair.FirstBone);
            const int32 Second = Pose.BoneNames.IndexOfByKey(Pair.SecondBone);
            if (First == INDEX_NONE || Second == INDEX_NONE || Pair.Shapes.IsEmpty())
            {
                continue;
            }
            bFound = true;
            if (JJAnimReviewFindings::IsIgnoredBone(Pair.FirstBone, Profile.IgnoredBones)
                || JJAnimReviewFindings::IsIgnoredBone(Pair.SecondBone, Profile.IgnoredBones))
            {
                continue;
            }

            const FString Message = TEXT("with=") + Pair.SecondBone.ToString();
            for (int32 Index = 0; Index < Count; ++Index)
            {
                const FJJReviewPoseSample& Sample = Pose.Samples[Index];
                const FTransform FirstBone = Bone(Sample, First);
                const FTransform SecondBone = Bone(Sample, Second);
                double Deepest = 0;
                for (const FJJReviewBodyShapePair& Shapes : Pair.Shapes)
                {
                    const double Depth = JJAnimReviewChecks::OverlapDepth(Shapes.First, FirstBone, Shapes.Second, SecondBone);
                    Deepest = FMath::Max(Deepest, Depth - Shapes.ReferenceOverlap);
                }
                if (Deepest > Setting.Threshold)
                {
                    Add(Results, Key, Setting.Severity, Pair.FirstBone, Sample.SourceFrame, Sample.SourceFrame,
                        Deepest, Setting.Threshold, TEXT("cm"), Message);
                }
            }
        }
        if (!bFound)
        {
            Add(Results, Key, TEXT("skipped"), NAME_None, 0, 0, 0, Setting.Threshold, TEXT("cm"), TEXT("PhysicsAsset 또는 검사할 몸 도형 쌍 없음"));
        }
    }
}

double JJAnimReviewChecks::BendDegrees(const FVector& U, const FVector& V)
{
    if (U.IsNearlyZero() || V.IsNearlyZero())
    {
        return 0;
    }
    return JJAnimReviewChecksPrivate::VectorAngle(U, V);
}

double JJAnimReviewChecks::OverlapDepth(const FJJReviewBodyShape& First, const FTransform& FirstBone,
    const FJJReviewBodyShape& Second, const FTransform& SecondBone, FSegmentDistance MeasureDistance)
{
    const FVector FirstStart = FirstBone.TransformPosition(First.Start);
    const FVector FirstEnd = FirstBone.TransformPosition(First.End);
    const FVector SecondStart = SecondBone.TransformPosition(Second.Start);
    const FVector SecondEnd = SecondBone.TransformPosition(Second.End);
    double Distance = 0.0;
    if (MeasureDistance)
    {
        Distance = MeasureDistance(FirstStart, FirstEnd, SecondStart, SecondEnd);
    }
    else
    {
        FVector ClosestFirst;
        FVector ClosestSecond;
        FMath::SegmentDistToSegmentSafe(FirstStart, FirstEnd, SecondStart, SecondEnd, ClosestFirst, ClosestSecond);
        Distance = FVector::Distance(ClosestFirst, ClosestSecond);
    }
    const double RadiusFirst = First.Radius * FirstBone.GetScale3D().GetAbsMax();
    const double RadiusSecond = Second.Radius * SecondBone.GetScale3D().GetAbsMax();
    return RadiusFirst + RadiusSecond - Distance;
}

TArray<FJJReviewCheckResult> JJAnimReviewChecks::Evaluate(const FJJReviewPoseData& Pose,
    const FJJReviewProfileSettings& Profile, const FJJReviewCheckContext& Context)
{
    using namespace JJAnimReviewChecksPrivate;
    TArray<FJJReviewCheckResult> Results;
    FString Unused;
    FString Error;
    // Reuse the hash input validation, including finite transforms and topology.
    const bool bNoSamples = Pose.Samples.IsEmpty();
    if (!JJAnimReviewModel::ComputeContentId(Pose, Unused, Error))
    {
        Add(Results, TEXT("input"), TEXT("failed"), NAME_None, 0, 0, 0, 0, TEXT(""), Error);
        if (!bNoSamples)
        {
            return Results;
        }
    }
    const int32 Count = FMath::Min(Pose.Samples.Num(), 10000);
    if (Count < Pose.Samples.Num())
    {
        Add(Results, TEXT("coverage"), TEXT("warning"), NAME_None, 0, 0, Count, Pose.Samples.Num(), TEXT("samples"),
            TEXT("Checks limited to first 10000 samples; identity and loop endpoints use full pose."));
    }
    for (const TPair<FName, FJJReviewCheckSettings>& Entry : Profile.Checks)
    {
        const FString Key = Entry.Key.ToString();
        // Preserve the input failure and still explain why the windowed checks could not run.
        const bool bBodySpeed = Key == TEXT("body_speed");
        const bool bArmStill = Key == TEXT("arm_still");
        if (bNoSamples && !bBodySpeed && !bArmStill)
        {
            continue;
        }

        const double Limit = Entry.Value.Threshold;
        const int32 Before = Results.Num();
        auto Report = [&](FName Name, int32 First, int32 Last, double Value, const FString& Unit)
        {
            if (Value > Limit)
            {
                Add(Results, Key, Entry.Value.Severity, Name, First, Last, Value, Limit, Unit, TEXT(""));
            }
        };
        auto Warn = [&](const FString& Message)
        {
            Add(Results, Key, TEXT("warning"), NAME_None, 0, 0, 0, Limit, TEXT(""), Message);
        };
        const FJJReviewSkippedCheck* Skip = Context.SkipChecks.FindByPredicate([&](const FJJReviewSkippedCheck& Item)
        {
            return FName(*Item.Check) == Entry.Key;
        });
        if (Skip)
        {
            Add(Results, Key, TEXT("skipped"), NAME_None, 0, 0, 0, Limit, TEXT(""), Skip->Reason);
            continue;
        }
        if (!Entry.Value.bEnabled)
        {
            Add(Results, Key, TEXT("skipped"), NAME_None, 0, 0, 0, Limit, TEXT(""), TEXT("Disabled by profile"));
            continue;
        }
        if (Key == TEXT("loop_mismatch") && !Context.bLooping)
        {
            Add(Results, Key, TEXT("skipped"), NAME_None, 0, 0, 0, Limit, TEXT(""), TEXT("Loop check disabled for this clip"));
            continue;
        }
        if (Key == TEXT("socket_drift") && Profile.SocketBonePairs.IsEmpty())
        {
            Add(Results, Key, TEXT("skipped"), NAME_None, 0, 0, 0, Limit, TEXT(""), TEXT("No configured socket pairs"));
            continue;
        }
        const bool bNeedsTwoSamples = Key != TEXT("joint_range") && !bBodySpeed && !bArmStill;
        if (!FMath::IsFinite(Limit) || Limit < 0 || (Count < 2 && bNeedsTwoSamples))
        {
            Warn(TEXT("Invalid threshold or fewer than two samples"));
            continue;
        }
        if (Key == TEXT("foot_sliding") || Key == TEXT("penetration"))
        {
            const TArray<FName>& Names = Key == TEXT("foot_sliding") ? Profile.FootBones : Profile.PenetrationBones;
            if (Names.IsEmpty())
            {
                Warn(TEXT("No configured bones; ground check was not performed"));
            }
            for (FName Name : Names)
            {
                const int32 B = Pose.BoneNames.IndexOfByKey(Name);
                if (B == INDEX_NONE)
                {
                    Warn(TEXT("Missing configured bone: ") + Name.ToString());
                    continue;
                }
                int32 ContactStart = INDEX_NONE;
                FVector Anchor = FVector::ZeroVector;
                double GroundHeight = Profile.GroundHeightCm;
                if (Profile.bGroundFromClip && Key == TEXT("foot_sliding"))
                {
                    GroundHeight = Bone(Pose.Samples[0], B).GetTranslation().Z;
                    for (const FJJReviewPoseSample& Sample : Pose.Samples)
                    {
                        GroundHeight = FMath::Min(GroundHeight, Bone(Sample, B).GetTranslation().Z);
                    }
                }
                for (int32 I = 0; I < Count; ++I)
                {
                    const auto& S = Pose.Samples[I];
                    const FVector P = Bone(S, B).GetTranslation();
                    if (Key == TEXT("penetration"))
                    {
                        Report(Name, S.SourceFrame, S.SourceFrame, Profile.GroundHeightCm - P.Z, TEXT("cm"));
                        continue;
                    }
                    const double Dt = I > 0 ? S.TimeSeconds - Pose.Samples[I - 1].TimeSeconds : 0;
                    const double VerticalSpeed = Dt > 0
                        ? FMath::Abs(P.Z - Bone(Pose.Samples[I - 1], B).GetTranslation().Z) / Dt : 0;
                    const double HorizontalSpeed = Dt > 0
                        ? FVector::Dist2D(P, Bone(Pose.Samples[I - 1], B).GetTranslation()) / Dt : 0;
                    if (FMath::Abs(P.Z - GroundHeight) <= Profile.ContactHeightCm
                        && VerticalSpeed <= Profile.ContactSpeedCmPerSecond
                        && (!Profile.bGroundFromClip
                            || HorizontalSpeed <= Profile.EstimatedContactMaxHorizontalSpeedCmPerSecond))
                    {
                        if (ContactStart == INDEX_NONE)
                        {
                            ContactStart = S.SourceFrame;
                            Anchor = P;
                        }
                        Report(Name, ContactStart, S.SourceFrame, FVector::Dist2D(P, Anchor), TEXT("cm"));
                    }
                    else
                    {
                        ContactStart = INDEX_NONE;
                    }
                }
            }
        }
        else if (Key == TEXT("pop") || Key == TEXT("pop_distance") || Key == TEXT("root_discontinuity"))
        {
            EvaluateVectorPops(Results, Pose, Profile, Context, Key, Entry.Value, Count);
        }
        else if (Key == TEXT("loop_mismatch"))
        {
            for (int32 B = 0; B < Pose.BoneNames.Num(); ++B)
            {
                if (JJAnimReviewFindings::IsIgnoredBone(Pose.BoneNames[B], Profile.IgnoredBones))
                {
                    continue;
                }
                // Local pose isolates intended root travel from articulation at the seam.
                FTransform A = Bone(Pose.Samples[0], B);
                FTransform Z = Bone(Pose.Samples.Last(), B);
                const int32 Parent = Pose.ParentIndices[B];
                if (Parent != INDEX_NONE)
                {
                    A = A.GetRelativeTransform(Bone(Pose.Samples[0], Parent));
                    Z = Z.GetRelativeTransform(Bone(Pose.Samples.Last(), Parent));
                    Report(Pose.BoneNames[B], 0, Pose.Samples.Last().SourceFrame,
                        FVector::Distance(A.GetTranslation(), Z.GetTranslation()), TEXT("cm"));
                }
                Report(Pose.BoneNames[B], 0, Pose.Samples.Last().SourceFrame,
                    Angle(A.GetRotation(), Z.GetRotation()), TEXT("deg"));
            }
        }
        else if (Key == TEXT("socket_drift"))
        {
            if (Context.Sockets.Num() != Profile.SocketBonePairs.Num())
            {
                Warn(TEXT("Some socket/bone bindings could not be resolved"));
            }
            for (const FJJReviewSocket& Socket : Context.Sockets)
            {
                const int32 P = Pose.BoneNames.IndexOfByKey(Socket.Parent);
                const int32 B = Pose.BoneNames.IndexOfByKey(Socket.Target);
                if (P == INDEX_NONE || B == INDEX_NONE)
                {
                    Warn(TEXT("Socket binding references missing bone"));
                    continue;
                }
                double Baseline = 0;
                for (int32 I = 0; I < Count; ++I)
                {
                    const auto& S = Pose.Samples[I];
                    const double Distance = FVector::Distance((Socket.Local * Bone(S, P)).GetTranslation(), Bone(S, B).GetTranslation());
                    if (I == 0)
                    {
                        Baseline = Distance;
                    }
                    Report(Socket.Socket, S.SourceFrame, S.SourceFrame, FMath::Abs(Distance - Baseline), TEXT("cm"));
                }
            }
        }
        else if (Key == TEXT("limb_direction") || Key == TEXT("limb_flip"))
        {
            EvaluateLimbs(Results, Pose, Profile, Context, Key, Entry.Value, Count);
        }
        else if (Key == TEXT("body_overlap"))
        {
            EvaluateBodyOverlap(Results, Pose, Profile, Context, Key, Entry.Value, Count);
        }
        else if (Key == TEXT("joint_range"))
        {
            EvaluateJointRange(Results, Pose, Profile, Context, Key, Entry.Value, Count);
        }
        else if (bBodySpeed)
        {
            EvaluateBodySpeed(Results, Pose, Profile, Context, Key, Entry.Value, Count);
        }
        else if (bArmStill)
        {
            EvaluateArmStill(Results, Pose, Profile, Key, Entry.Value, Count);
        }
        else if (Key == TEXT("joint_limits"))
        {
            TMap<FName, TMap<int32, int32>> LastResultByBoneAxis;
            if (Context.Joints.IsEmpty())
            {
                Add(Results, Key, TEXT("skipped"), NAME_None, 0, 0, 0, Limit, TEXT("deg"), TEXT("No Physics Asset angular constraints"));
            }
            for (const FJJReviewJoint& Joint : Context.Joints)
            {
                if (JJAnimReviewFindings::IsIgnoredBone(Joint.Child, Profile.IgnoredBones))
                {
                    continue;
                }
                const int32 C = Pose.BoneNames.IndexOfByKey(Joint.Child);
                const int32 P = Pose.BoneNames.IndexOfByKey(Joint.Parent);
                if (C == INDEX_NONE || P == INDEX_NONE)
                {
                    Warn(TEXT("Constraint references missing bone"));
                    continue;
                }
                for (int32 I = 0; I < Count; ++I)
                {
                    const auto& S = Pose.Samples[I];
                    const FQuat Q = (Joint.ChildFrame * Bone(S, C)).GetRelativeTransform(Joint.ParentFrame * Bone(S, P)).GetRotation();
                    FQuat Swing;
                    FQuat Twist;
                    Q.ToSwingTwist(FVector::XAxisVector, Swing, Twist);
                    const FVector Axis = Swing.GetRotationAxis();
                    const FVector Angles(FMath::RadiansToDegrees(Twist.GetAngle()),
                        FMath::Abs(FMath::RadiansToDegrees(Swing.GetAngle()) * Axis.Z),
                        FMath::Abs(FMath::RadiansToDegrees(Swing.GetAngle()) * Axis.Y));
                    const TCHAR* Axes[] =
                    {
                        TEXT("twist"), TEXT("swing1"), TEXT("swing2")
                    };
                    for (int32 K = 0; K < 3; ++K)
                    {
                        if (Joint.Motion[K] == 1)
                        {
                            const double Measured = FMath::Abs(FMath::UnwindDegrees(Angles[K]));
                            const double Bound = Joint.LimitsDegrees[K];
                            const double Excess = Measured - Bound;
                            if (Excess > Limit)
                            {
                                TMap<int32, int32>& LastResultByAxis = LastResultByBoneAxis.FindOrAdd(Joint.Child);
                                const int32* PreviousIndex = LastResultByAxis.Find(K);
                                const int32 ResultIndex = Add(Results, Key, Entry.Value.Severity,
                                    Joint.Child, S.SourceFrame, S.SourceFrame, Excess, Limit, TEXT("deg"),
                                    FString::Printf(TEXT("axis=%s angle=%.3fdeg limit=%.3fdeg motion=%d (limited)"),
                                        Axes[K], Measured, Bound, Joint.Motion[K]),
                                    PreviousIndex ? *PreviousIndex : INDEX_NONE);
                                LastResultByAxis.Add(K, ResultIndex);
                            }
                        }
                    }
                }
            }
        }
        else
        {
            Warn(TEXT("Unknown check key"));
        }
        if (Results.Num() == Before)
        {
            Add(Results, Key, TEXT("passed"), NAME_None, 0, 0, 0, Limit, TEXT(""), TEXT(""));
        }
    }
    for (const FJJReviewSkippedCheck& Skip : Context.SkipChecks)
    {
        if (!Profile.Checks.Contains(FName(*Skip.Check)) && !JJAnimReviewWeapons::IsCheck(Skip.Check))
        {
            Add(Results, Skip.Check, TEXT("skipped"), NAME_None, 0, 0, 0, 0, TEXT(""), Skip.Reason);
        }
    }
    return Results;
}
