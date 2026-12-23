#include "JJAnimReviewChecks.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewFindings.h"

namespace JJAnimReviewChecksPrivate
{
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
        if (Results.IsValidIndex(PreviousIndex))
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
    double VectorAngle(const FVector& A, const FVector& B)
    {
        return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(A.GetSafeNormal() | B.GetSafeNormal(), -1.0, 1.0)));
    }

    struct FLimbSample
    {
        double Bend = 0;
        FVector LocalNormal = FVector::ZeroVector;
        FVector Axis = FVector::ZeroVector;
        FVector Pole = FVector::ZeroVector;
    };

    FLimbSample LimbSample(const FJJReviewPoseSample& Sample, int32 Upper, int32 Middle, int32 End)
    {
        const FTransform Joint = Bone(Sample, Middle);
        const FVector U = Joint.GetLocation() - Bone(Sample, Upper).GetLocation();
        const FVector V = Bone(Sample, End).GetLocation() - Joint.GetLocation();

        FLimbSample Result;
        Result.Bend = JJAnimReviewChecks::BendDegrees(U, V);
        Result.LocalNormal = Joint.InverseTransformVectorNoScale(FVector::CrossProduct(U, V).GetSafeNormal());
        Result.Axis = (U + V).GetSafeNormal();
        Result.Pole = (U - Result.Axis * (U | Result.Axis)).GetSafeNormal();
        return Result;
    }

    void EvaluateLimbs(TArray<FJJReviewCheckResult>& Results, const FJJReviewPoseData& Pose,
        const FJJReviewProfileSettings& Profile, const FJJReviewCheckContext& Context,
        const FString& Key, const FJJReviewCheckSettings& Setting, int32 Count)
    {
        const bool bDirection = Key == TEXT("limb_direction");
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

            TArray<FLimbSample> Samples;
            Samples.Reserve(Count);
            for (int32 Index = 0; Index < Count; ++Index)
            {
                Samples.Add(LimbSample(Pose.Samples[Index], Upper, Middle, End));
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

            for (int32 Index = 0; Index < Count; ++Index)
            {
                const FLimbSample& Sample = Samples[Index];
                double Value = 0;
                if (bDirection)
                {
                    if (Sample.Bend <= 10 || Sample.LocalNormal.IsNearlyZero())
                    {
                        continue;
                    }
                    Value = VectorAngle(Sample.LocalNormal, Axis);
                    if (!(Sample.Bend > 35 && Value > Setting.Threshold)
                        && !(Value > FMath::Max(Setting.Threshold, 120.0)))
                    {
                        continue;
                    }
                }
                else
                {
                    if (Index == 0)
                    {
                        continue;
                    }
                    const FLimbSample& Prior = Samples[Index - 1];
                    if (Sample.Bend <= 20 || Prior.Bend <= 20 || Sample.Axis.IsNearlyZero()
                        || Prior.Axis.IsNearlyZero() || Sample.Pole.IsNearlyZero() || Prior.Pole.IsNearlyZero())
                    {
                        continue;
                    }
                    const double Delta = Pose.Samples[Index].TimeSeconds - Pose.Samples[Index - 1].TimeSeconds;
                    const double SourceInterval = static_cast<double>(Pose.RateDenominator) / Pose.RateNumerator;
                    if (Delta <= 0 || (Index == Pose.Samples.Num() - 1 && Delta < SourceInterval * 0.5))
                    {
                        continue;
                    }
                    const FQuat Transport = FQuat::FindBetweenNormals(Prior.Axis, Sample.Axis);
                    Value = VectorAngle(Transport.RotateVector(Prior.Pole), Sample.Pole) / (30.0 * Delta);
                    if (Value <= Setting.Threshold)
                    {
                        continue;
                    }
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
    const FJJReviewBodyShape& Second, const FTransform& SecondBone)
{
    FVector ClosestFirst;
    FVector ClosestSecond;
    FMath::SegmentDistToSegmentSafe(FirstBone.TransformPosition(First.Start), FirstBone.TransformPosition(First.End),
        SecondBone.TransformPosition(Second.Start), SecondBone.TransformPosition(Second.End), ClosestFirst, ClosestSecond);
    const double RadiusFirst = First.Radius * FirstBone.GetScale3D().GetAbsMax();
    const double RadiusSecond = Second.Radius * SecondBone.GetScale3D().GetAbsMax();
    return RadiusFirst + RadiusSecond - FVector::Distance(ClosestFirst, ClosestSecond);
}

TArray<FJJReviewCheckResult> JJAnimReviewChecks::Evaluate(const FJJReviewPoseData& Pose,
    const FJJReviewProfileSettings& Profile, const FJJReviewCheckContext& Context)
{
    using namespace JJAnimReviewChecksPrivate;
    TArray<FJJReviewCheckResult> Results;
    FString Unused;
    FString Error;
    // Reuse the hash input validation, including finite transforms and topology.
    if (!JJAnimReviewModel::ComputeContentId(Pose, Unused, Error))
    {
        Add(Results, TEXT("input"), TEXT("failed"), NAME_None, 0, 0, 0, 0, TEXT(""), Error);
        return Results;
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
        if (!FMath::IsFinite(Limit) || Limit < 0 || Count < 2)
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
        else if (Key == TEXT("pop") || Key == TEXT("root_discontinuity"))
        {
            const int32 Bones = Key == TEXT("pop") ? Pose.BoneNames.Num() : 1;
            for (int32 B = 0; B < Bones; ++B)
            {
                if (Key == TEXT("pop") && JJAnimReviewFindings::IsIgnoredBone(Pose.BoneNames[B], Profile.IgnoredBones))
                {
                    continue;
                }
                for (int32 I = 2; I < Count; ++I)
                {
                    const auto& A = Pose.Samples[I - 2];
                    const auto& M = Pose.Samples[I - 1];
                    const auto& Z = Pose.Samples[I];
                    const double Dt0 = M.TimeSeconds - A.TimeSeconds;
                    const double Dt1 = Z.TimeSeconds - M.TimeSeconds;
                    if (Dt0 <= 0 || Dt1 <= 0)
                    {
                        continue;
                    }
                    const FTransform T0 = Key == TEXT("pop") ? Bone(A, B) : A.RootMotion.ToTransform();
                    const FTransform T1 = Key == TEXT("pop") ? Bone(M, B) : M.RootMotion.ToTransform();
                    const FTransform T2 = Key == TEXT("pop") ? Bone(Z, B) : Z.RootMotion.ToTransform();
                    const FVector Expected = T1.GetTranslation() + (T1.GetTranslation() - T0.GetTranslation()) * (Dt1 / Dt0);
                    const double PositionJump = FVector::Distance(Expected, T2.GetTranslation());
                    if (Key == TEXT("pop"))
                    {
                        const FQuat Delta = T1.GetRotation() * T0.GetRotation().Inverse();
                        const FQuat Predicted = FQuat::Slerp(FQuat::Identity, Delta, Dt1 / Dt0) * T1.GetRotation();
                        Report(Pose.BoneNames[B], Z.SourceFrame, Z.SourceFrame,
                            Angle(Predicted, T2.GetRotation()), TEXT("deg"));
                        // Profile pop threshold is angular; translational impulses use root-discontinuity cm threshold.
                        const FJJReviewCheckSettings* Linear = Profile.Checks.Find(TEXT("root_discontinuity"));
                        if (Linear && PositionJump > Linear->Threshold)
                        {
                            Add(Results, Key, Entry.Value.Severity, Pose.BoneNames[B], Z.SourceFrame, Z.SourceFrame,
                                PositionJump, Linear->Threshold, TEXT("cm"), TEXT("Linear velocity impulse"));
                        }
                    }
                    else
                    {
                        Report(Pose.BoneNames[0], Z.SourceFrame, Z.SourceFrame, PositionJump, TEXT("cm"));
                    }
                }
            }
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
        if (!Profile.Checks.Contains(FName(*Skip.Check)))
        {
            Add(Results, Skip.Check, TEXT("skipped"), NAME_None, 0, 0, 0, 0, TEXT(""), Skip.Reason);
        }
    }
    return Results;
}
