#include "JJAnimReviewBodySpeed.h"

#include "Containers/StaticArray.h"

#include <cmath>

namespace JJAnimReviewBodySpeedPrivate
{
    enum EPart
    {
        Travel, Jump, Body, Neck, Waist,
        Shoulder, Elbow, Forearm, Wrist, Hand, Hip, Knee, Ankle, Foot,
        PartCount,
        SidePartCount = PartCount - Shoulder,
        SpeedCount = PartCount + SidePartCount
    };

    struct FLimit
    {
        const TCHAR* PartName;
        const TCHAR* Bone;
        double Speeds[3]; // Female, male, machine.
        bool bLinear;
        bool bCanFail;
    };

    // speed.py LIMITS in EPart order.
    constexpr FLimit Limits[PartCount] =
    {
        { TEXT("몸 이동"),         TEXT("pelvis"),   { 9.7, 12.4, 24.8 },   true,  false },
        { TEXT("위로 뛰어오름"),   TEXT("pelvis"),   { 2.7, 3.3, 6.6 },     true,  false },
        { TEXT("몸 전체 회전"),    TEXT("pelvis"),   { 1000, 1000, 2000 }, false, false },
        { TEXT("목"),             TEXT("head"),     { 780, 780, 1560 },   false, true },
        { TEXT("허리"),           TEXT("spine_05"), { 910, 910, 1820 },   false, true },
        { TEXT("어깨"),           TEXT("upperarm"), { 1500, 1500, 3000 }, false, true },
        { TEXT("팔꿈치"),         TEXT("lowerarm"), { 2450, 2450, 4900 }, false, true },
        { TEXT("아래팔 비틀기"),   TEXT("lowerarm"), { 2200, 2200, 4400 }, false, true },
        { TEXT("손목"),           TEXT("hand"),     { 1000, 1000, 2000 }, false, true },
        { TEXT("손"),             TEXT("hand"),     { 12, 12, 24 },       true,  true },
        { TEXT("고관절"),         TEXT("thigh"),    { 1000, 1000, 2000 }, false, true },
        { TEXT("무릎"),           TEXT("calf"),     { 1890, 1890, 3780 }, false, true },
        { TEXT("발목"),           TEXT("foot"),     { 1000, 1000, 2000 }, false, true },
        { TEXT("발"),             TEXT("foot"),     { 14, 14, 28 },       true,  true }
    };

    struct FSide
    {
        FVector ShoulderDirection;
        double ElbowAngle;
        FQuat ForearmTwist;
        FVector WristDirection;
        FVector HandPosition;
        FVector HipDirection;
        double KneeAngle;
        FQuat AnkleRotation;
        FVector FootPosition;
    };

    struct FBodySpeedFrame
    {
        FVector PelvisPosition;
        FQuat BodyRotation;
        FQuat NeckRotation;
        FQuat WaistRotation;
        FSide Sides[2];
    };

    using FBoneIndices = TStaticArray<int32, SpeedCount>;
    using FPartDeltas = TStaticArray<double, SpeedCount>;

    FVector Normalize(const FVector& Vector)
    {
        const double Length = Vector.Size();
        return Length > 1.e-9 ? Vector / Length : FVector::ZeroVector;
    }

    double VectorAngle(const FVector& A, const FVector& B)
    {
        return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(A, B), -1.0, 1.0)));
    }

    double QuatAngle(const FQuat& A, const FQuat& B)
    {
        return 2.0 * FMath::RadiansToDegrees(FMath::Acos(FMath::Min(1.0, FMath::Abs(A | B))));
    }

    // twist_about with the unit X axis. A degenerate projected quaternion returns identity.
    FQuat TwistAboutX(const FQuat& Rotation)
    {
        const FQuat Twist(Rotation.X, 0.0, 0.0, Rotation.W);
        const double Length = Twist.Size();
        return Length > 1.e-6 ? Twist * (1.0 / Length) : FQuat::Identity;
    }

    FBodySpeedFrame MeasureFrame(const FJJReviewPoseSample& Sample, const FBoneIndices& Indices)
    {
        auto Transform = [&](int32 Index)
        {
            return Sample.ComponentTransforms[Indices[Index]].ToTransform();
        };
        const FTransform Pelvis = Transform(Body);
        const FQuat Spine = Transform(Waist).GetRotation();
        const FQuat PelvisInverse = Pelvis.GetRotation().Inverse();
        const FQuat SpineInverse = Spine.Inverse();

        FBodySpeedFrame Result;
        Result.PelvisPosition = Pelvis.GetTranslation();
        Result.BodyRotation = Pelvis.GetRotation();
        Result.NeckRotation = SpineInverse * Transform(Neck).GetRotation();
        Result.WaistRotation = PelvisInverse * Spine;
        for (int32 Side = 0; Side < UE_ARRAY_COUNT(Result.Sides); ++Side)
        {
            const int32 Offset = Side * SidePartCount;
            const FTransform UpperArm = Transform(Shoulder + Offset);
            const FTransform LowerArm = Transform(Elbow + Offset);
            const FTransform HandBone = Transform(Hand + Offset);
            const FTransform Thigh = Transform(Hip + Offset);
            const FTransform Calf = Transform(Knee + Offset);
            const FTransform FootBone = Transform(Foot + Offset);

            const FVector UpperDirection = Normalize(LowerArm.GetTranslation() - UpperArm.GetTranslation());
            const FVector ForearmDirection = Normalize(HandBone.GetTranslation() - LowerArm.GetTranslation());
            const FVector ThighDirection = Normalize(Calf.GetTranslation() - Thigh.GetTranslation());
            const FVector ShinDirection = Normalize(FootBone.GetTranslation() - Calf.GetTranslation());
            const FQuat WristRotation = LowerArm.GetRotation().Inverse() * HandBone.GetRotation();

            FSide& Values = Result.Sides[Side];
            Values.ShoulderDirection = SpineInverse.RotateVector(UpperDirection);
            Values.ElbowAngle = VectorAngle(UpperDirection, ForearmDirection);
            Values.ForearmTwist = TwistAboutX(WristRotation);
            Values.WristDirection = WristRotation.RotateVector(FVector(1.0, 0.0, 0.0));
            Values.HandPosition = HandBone.GetTranslation() - Result.PelvisPosition;
            Values.HipDirection = PelvisInverse.RotateVector(ThighDirection);
            Values.KneeAngle = VectorAngle(ThighDirection, ShinDirection);
            Values.AnkleRotation = Calf.GetRotation().Inverse() * FootBone.GetRotation();
            Values.FootPosition = FootBone.GetTranslation() - Result.PelvisPosition;
        }
        return Result;
    }

    FPartDeltas Diff(const FBodySpeedFrame& Start, const FBodySpeedFrame& End)
    {
        const FVector PelvisDelta = End.PelvisPosition - Start.PelvisPosition;
        FPartDeltas Deltas;
        Deltas[Travel] = std::hypot(PelvisDelta.X, PelvisDelta.Y) / 100.0;
        Deltas[Jump] = PelvisDelta.Z / 100.0;
        Deltas[Body] = QuatAngle(Start.BodyRotation, End.BodyRotation);
        Deltas[Neck] = QuatAngle(Start.NeckRotation, End.NeckRotation);
        Deltas[Waist] = QuatAngle(Start.WaistRotation, End.WaistRotation);
        for (int32 Side = 0; Side < UE_ARRAY_COUNT(Start.Sides); ++Side)
        {
            const int32 Offset = Side * SidePartCount;
            const FSide& A = Start.Sides[Side];
            const FSide& B = End.Sides[Side];
            Deltas[Shoulder + Offset] = VectorAngle(A.ShoulderDirection, B.ShoulderDirection);
            Deltas[Elbow + Offset] = FMath::Abs(A.ElbowAngle - B.ElbowAngle);
            Deltas[Forearm + Offset] = QuatAngle(A.ForearmTwist, B.ForearmTwist);
            Deltas[Wrist + Offset] = VectorAngle(A.WristDirection, B.WristDirection);
            Deltas[Hand + Offset] = (A.HandPosition - B.HandPosition).Size() / 100.0;
            Deltas[Hip + Offset] = VectorAngle(A.HipDirection, B.HipDirection);
            Deltas[Knee + Offset] = FMath::Abs(A.KneeAngle - B.KneeAngle);
            Deltas[Ankle + Offset] = QuatAngle(A.AnkleRotation, B.AnkleRotation);
            Deltas[Foot + Offset] = (A.FootPosition - B.FootPosition).Size() / 100.0;
        }
        return Deltas;
    }
}

TArray<JJAnimReviewBodySpeed::FPeak> JJAnimReviewBodySpeed::FindPeaks(
    const FJJReviewPoseData& Pose, int32 Count, const FString& Standard)
{
    using namespace JJAnimReviewBodySpeedPrivate;
    constexpr double MinimumWindowSeconds = 1.0 / 15.0 - 0.0001;
    if (Count < 2 || Pose.Samples[Count - 1].TimeSeconds - Pose.Samples[0].TimeSeconds < MinimumWindowSeconds)
    {
        return {};
    }

    const TCHAR* Standards[] =
    {
        TEXT("female"), TEXT("male"), TEXT("machine")
    };
    int32 StandardIndex = INDEX_NONE;
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Standards); ++Index)
    {
        if (Standard.Equals(Standards[Index], ESearchCase::CaseSensitive))
        {
            StandardIndex = Index;
            break;
        }
    }
    if (StandardIndex == INDEX_NONE)
    {
        return {};
    }

    TArray<FPeak> Peaks;
    Peaks.Reserve(SpeedCount);
    FBoneIndices Indices;
    for (int32 Index = 0; Index < SpeedCount; ++Index)
    {
        const FLimit& Limit = Limits[Index < PartCount ? Index : Index - SidePartCount];
        FString BoneName(Limit.Bone);
        if (Index >= Shoulder)
        {
            BoneName += Index < PartCount ? TEXT("_l") : TEXT("_r");
        }

        FPeak& Peak = Peaks.AddDefaulted_GetRef();
        Peak.Bone = FName(*BoneName);
        Peak.PartName = Limit.PartName;
        Peak.Unit = Limit.bLinear ? TEXT("m/s") : TEXT("도/s");
        Peak.bLinear = Limit.bLinear;
        Peak.bCanFail = Limit.bCanFail;
        Peak.Limit = Limit.Speeds[StandardIndex];
        Indices[Index] = Pose.BoneNames.IndexOfByKey(Peak.Bone);
        if (Indices[Index] == INDEX_NONE)
        {
            return {};
        }
    }

    TArray<FBodySpeedFrame> Frames;
    Frames.Reserve(Count);
    for (int32 Index = 0; Index < Count; ++Index)
    {
        Frames.Add(MeasureFrame(Pose.Samples[Index], Indices));
    }

    int32 End = 0;
    for (int32 Start = 0; Start < Count; ++Start)
    {
        const double StartTime = Pose.Samples[Start].TimeSeconds;
        End = FMath::Max(End, Start + 1);
        while (End < Count && Pose.Samples[End].TimeSeconds - StartTime < MinimumWindowSeconds)
        {
            ++End;
        }
        if (End == Count)
        {
            break;
        }

        const double Seconds = Pose.Samples[End].TimeSeconds - StartTime;
        const FPartDeltas Deltas = Diff(Frames[Start], Frames[End]);
        for (int32 Index = 0; Index < SpeedCount; ++Index)
        {
            FPeak& Peak = Peaks[Index];
            const double Speed = Deltas[Index] / Seconds;
            if (Peak.StartSample == INDEX_NONE || Speed > Peak.Speed)
            {
                Peak.Speed = Speed;
                Peak.StartSample = Start;
                Peak.EndSample = End;
            }
        }
    }
    return Peaks;
}
