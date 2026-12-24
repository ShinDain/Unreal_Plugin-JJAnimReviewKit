#include "JJAnimReviewJointRange.h"

#include "Containers/StaticArray.h"

#include <cmath>

namespace JJAnimReviewJointRangePrivate
{
    const FVector Front(0, 1, 0);
    const FVector Left(1, 0, 0);
    const FVector Up(0, 0, 1);

    enum EBone
    {
        Pelvis, Spine, Head, UpperArm, LowerArm, Hand, Thigh, Calf, Foot,
        SideBoneCount = Foot - UpperArm + 1,
        BoneCount = UpperArm + 2 * SideBoneCount
    };

    enum EMeasure
    {
        NeckFlex, NeckSide, NeckTurn, WaistFlex, WaistSide, WaistTurn,
        ShoulderBack, ElbowBend, ForearmPalmUp, WristExt, WristThumbward,
        HipFlex, HipOut, HipTurn, KneeBend, AnkleUp, AnkleTilt, AnkleTurn,
        MeasureCount,
        SideMeasureCount = MeasureCount - ShoulderBack,
        TotalMeasureCount = ShoulderBack + 2 * SideMeasureCount
    };

    const FName BoneNames[BoneCount] =
    {
        TEXT("pelvis"), TEXT("spine_05"), TEXT("head"),
        TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l"),
        TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r"), TEXT("thigh_r"), TEXT("calf_r"), TEXT("foot_r")
    };

    struct FBounds
    {
        int32 Min;
        int32 Max;
    };

    struct FLimit
    {
        EBone Bone;
        const TCHAR* Name;
        const TCHAR* LowDirection;
        const TCHAR* HighDirection;
        FBounds Bounds[3]; // Female, male, machine.
        bool bTightSlack = false;
    };

    constexpr FLimit Limits[MeasureCount] =
    {
        { Head, TEXT("목"), TEXT("뒤로 젖힘"), TEXT("앞으로 숙임"), {{-77, 58}, {-77, 58}, {-100, 90}} },
        { Head, TEXT("목"), nullptr, TEXT("옆으로 기움"), {{0, 45}, {0, 45}, {0, 90}} },
        { Head, TEXT("목"), nullptr, TEXT("돌림"), {{0, 80}, {0, 80}, {0, 180}} },
        { Spine, TEXT("허리"), TEXT("뒤로 젖힘"), TEXT("앞으로 숙임"), {{-30, 90}, {-30, 90}, {-60, 120}} },
        { Spine, TEXT("허리"), nullptr, TEXT("옆으로 기움"), {{0, 30}, {0, 30}, {0, 60}} },
        { Spine, TEXT("허리"), nullptr, TEXT("돌림"), {{0, 50}, {0, 50}, {0, 180}} },
        { UpperArm, TEXT("어깨"), nullptr, TEXT("팔을 뒤로 뻗음"), {{-90, 60}, {-90, 60}, {-90, 90}}, true },
        { LowerArm, TEXT("팔꿈치"), TEXT("반대로 꺾임"), TEXT("굽힘"), {{-5, 150}, {-1, 145}, {-5, 165}}, true },
        { LowerArm, TEXT("아래팔"), TEXT("손바닥 아래로 비틂"), TEXT("손바닥 위로 비틂"), {{-82, 91}, {-77, 85}, {-180, 180}} },
        { Hand, TEXT("손목"), TEXT("손바닥 쪽 꺾임"), TEXT("손등 쪽 꺾임"), {{-74, 66}, {-74, 66}, {-100, 100}} },
        { Hand, TEXT("손목"), TEXT("새끼손가락 쪽 꺾임"), TEXT("엄지 쪽 꺾임"), {{-28, 19}, {-28, 19}, {-60, 60}} },
        { Thigh, TEXT("고관절"), TEXT("다리를 뒤로 뻗음"), TEXT("다리를 앞으로 듦"), {{-18, 134}, {-17, 130}, {-60, 150}} },
        { Thigh, TEXT("고관절"), TEXT("안쪽으로 모음"), TEXT("바깥으로 벌림"), {{-20, 40}, {-20, 40}, {-40, 80}} },
        { Thigh, TEXT("고관절"), TEXT("안쪽 돌림"), TEXT("바깥 돌림"), {{-43, 42}, {-35, 43}, {-90, 90}} },
        { Calf, TEXT("무릎"), TEXT("반대로 꺾임"), TEXT("굽힘"), {{-2, 142}, {-1, 138}, {-2, 165}}, true },
        { Foot, TEXT("발목"), TEXT("발끝을 내림"), TEXT("발끝을 올림"), {{-62, 38}, {-55, 38}, {-80, 50}} },
        { Foot, TEXT("발목"), nullptr, TEXT("옆으로 기움"), {{0, 30}, {0, 30}, {0, 45}} },
        { Foot, TEXT("발목"), nullptr, TEXT("종아리 축으로 돌아감"), {{0, 40}, {0, 40}, {0, 60}} }
    };

    using FBonePose = TStaticArray<FTransform, BoneCount>;
    using FAngles = TStaticArray<double, TotalMeasureCount>;

    double ClampUnit(double Value)
    {
        return FMath::Clamp(Value, -1.0, 1.0);
    }

    FVector Normalize(const FVector& Vector)
    {
        const double Length = Vector.Size();
        return Length > 1.e-9 ? Vector / Length : FVector::ZeroVector;
    }

    FVector Imaginary(const FQuat& Rotation)
    {
        return FVector(Rotation.X, Rotation.Y, Rotation.Z);
    }

    FQuat Shortest(const FQuat& Rotation)
    {
        return Rotation.W >= 0.0 ? Rotation : Rotation * -1.0;
    }

    FQuat TwistAbout(const FQuat& Rotation, const FVector& Axis)
    {
        const FVector UnitAxis = Normalize(Axis);
        const FVector Projection = UnitAxis * FVector::DotProduct(Imaginary(Rotation), UnitAxis);
        const FQuat Twist(Projection.X, Projection.Y, Projection.Z, Rotation.W);
        const double Length = Twist.Size();
        return Length > 1.e-6 ? Twist * (1.0 / Length) : FQuat::Identity;
    }

    // Parent-relative change expressed in the reference parent's upright body axes (rom.py rel).
    FQuat Relative(const FBonePose& Pose, const FBonePose& Reference, int32 Parent, int32 Bone)
    {
        const FQuat ParentRef = Reference[Parent].GetRotation();
        const FQuat Rest = ParentRef.Inverse() * Reference[Bone].GetRotation();
        const FQuat Current = Pose[Parent].GetRotation().Inverse() * Pose[Bone].GetRotation();
        return (ParentRef * (Current * Rest.Inverse()) * ParentRef.Inverse()).GetNormalized();
    }

    double AxisAngle(const FQuat& Rotation, const FVector& Axis)
    {
        const FQuat Q = Shortest(Rotation);
        return 2.0 * FMath::RadiansToDegrees(std::atan2(FVector::DotProduct(Imaginary(Q), Axis), Q.W));
    }

    double WrapDegrees(double Degrees)
    {
        // AxisAngle is in [-180, 180]; the reference wrap maps +180 to -180.
        return FMath::Fmod(Degrees + 180.0, 360.0) - 180.0;
    }

    FVector PitchRollYaw(const FQuat& Rotation)
    {
        const FQuat Twist = TwistAbout(Rotation, Up);
        const FQuat Swing = Shortest(Rotation * Twist.Inverse());
        const double Angle = 2.0 * FMath::RadiansToDegrees(FMath::Acos(ClampUnit(Swing.W)));
        const FVector Axis = Normalize(Imaginary(Swing));
        return FVector(-Angle * Axis.X, Angle * Axis.Y, WrapDegrees(AxisAngle(Twist, Up)));
    }

    FVector BoneDirection(const FBonePose& Pose, int32 Start, int32 End)
    {
        return Normalize(Pose[End].GetLocation() - Pose[Start].GetLocation());
    }

    FQuat BodyAxes(const FBonePose& Pose, const FBonePose& Reference, int32 Bone)
    {
        return Pose[Bone].GetRotation() * Reference[Bone].GetRotation().Inverse();
    }

    FVector Limb(const FBonePose& Pose, const FBonePose& Reference, int32 Parent, int32 Start, int32 End, double Side)
    {
        const FQuat Axes = BodyAxes(Pose, Reference, Parent);
        const FVector Direction = BoneDirection(Pose, Start, End);
        return FVector(
            FVector::DotProduct(Direction, Axes.RotateVector(Front)),
            FVector::DotProduct(Direction, Axes.RotateVector(Left)) * Side,
            FVector::DotProduct(Direction, Axes.RotateVector(Up)));
    }

    double Spin(const FBonePose& Pose, const FBonePose& Reference, int32 Parent, int32 Start, int32 End, double Side)
    {
        const FQuat Rotation = Relative(Pose, Reference, Parent, Start);
        const FVector Axis = BoneDirection(Reference, Start, End);
        return WrapDegrees(AxisAngle(TwistAbout(Rotation, Axis), Axis)) * Side;
    }

    FAngles Angles(const FBonePose& Pose, const FBonePose& Reference)
    {
        FAngles Out;
        const FVector Neck = PitchRollYaw(Relative(Pose, Reference, Spine, Head));
        const FVector Waist = PitchRollYaw(Relative(Pose, Reference, Pelvis, Spine));
        Out[NeckFlex] = Neck.X;
        Out[NeckSide] = FMath::Abs(Neck.Y);
        Out[NeckTurn] = FMath::Abs(Neck.Z);
        Out[WaistFlex] = Waist.X;
        Out[WaistSide] = FMath::Abs(Waist.Y);
        Out[WaistTurn] = FMath::Abs(Waist.Z);

        for (int32 Index = 0; Index < 2; ++Index)
        {
            const double Side = Index == 0 ? 1.0 : -1.0;
            const int32 BoneOffset = Index * SideBoneCount;
            const int32 AngleOffset = Index * SideMeasureCount;
            const int32 Upper = UpperArm + BoneOffset;
            const int32 Lower = LowerArm + BoneOffset;
            const int32 Wrist = Hand + BoneOffset;
            const int32 Hip = Thigh + BoneOffset;
            const int32 Knee = Calf + BoneOffset;
            const int32 Ankle = Foot + BoneOffset;

            const FVector Arm = Limb(Pose, Reference, Spine, Upper, Lower, Side);
            Out[ShoulderBack + AngleOffset] = FMath::RadiansToDegrees(FMath::Asin(ClampUnit(-Arm.X)));

            const FVector UpperDirection = BoneDirection(Pose, Upper, Lower);
            const FVector LowerDirection = BoneDirection(Pose, Lower, Wrist);
            const FVector Hinge = Pose[Upper].GetRotation().RotateVector(Up);
            const double Elbow = FMath::RadiansToDegrees(FMath::Acos(ClampUnit(UpperDirection | LowerDirection)));
            Out[ElbowBend + AngleOffset] = FMath::CopySign(Elbow, FVector::CrossProduct(UpperDirection, LowerDirection) | Hinge);

            const FQuat HandRotation = Pose[Wrist].GetRotation();
            const FVector HandLength = HandRotation.RotateVector(Side * Left);
            const FVector HandBack = HandRotation.RotateVector(Side * Front);
            const FVector HandThumb = HandRotation.RotateVector(-Side * Up);
            const double Extension = -(LowerDirection | HandBack);
            const double Thumbward = -(LowerDirection | HandThumb);
            const double WristBend = FMath::RadiansToDegrees(FMath::Acos(ClampUnit(LowerDirection | HandLength)));
            const double WristScale = WristBend / FMath::Max(std::hypot(Extension, Thumbward), 1.e-6);
            Out[WristExt + AngleOffset] = Extension * WristScale;
            Out[WristThumbward + AngleOffset] = Thumbward * WristScale;

            const FQuat Forearm = Pose[Lower].GetRotation().Inverse() * HandRotation;
            const FQuat RestForearm = Reference[Lower].GetRotation().Inverse() * Reference[Wrist].GetRotation();
            const FQuat ForearmDelta = Forearm * RestForearm.Inverse();
            Out[ForearmPalmUp + AngleOffset] = WrapDegrees(AxisAngle(TwistAbout(ForearmDelta, Left), Left));

            const FVector Leg = Limb(Pose, Reference, Pelvis, Hip, Knee, Side);
            Out[HipFlex + AngleOffset] = std::hypot(Leg.X, Leg.Z) > 0.3
                ? FMath::RadiansToDegrees(std::atan2(Leg.X, -Leg.Z)) : 0.0;
            Out[HipOut + AngleOffset] = FMath::RadiansToDegrees(FMath::Asin(ClampUnit(Leg.Y)));
            Out[HipTurn + AngleOffset] = Leg.Z < 0.5 ? Spin(Pose, Reference, Pelvis, Hip, Knee, Side) : 0.0;

            const FVector ThighDirection = BoneDirection(Pose, Hip, Knee);
            const FVector CalfDirection = BoneDirection(Pose, Knee, Ankle);
            const FVector KneeSide = BodyAxes(Pose, Reference, Hip).RotateVector(Left);
            const double KneeMagnitude = FMath::RadiansToDegrees(FMath::Acos(ClampUnit(ThighDirection | CalfDirection)));
            Out[KneeBend + AngleOffset] = FMath::CopySign(KneeMagnitude, -(FVector::CrossProduct(ThighDirection, CalfDirection) | KneeSide));

            const FQuat FootRotation = Shortest(Relative(Pose, Reference, Knee, Ankle));
            const double HalfSine = Imaginary(FootRotation).Size();
            const double AnkleScale = 2.0 * FMath::RadiansToDegrees(std::atan2(HalfSine, FootRotation.W)) / FMath::Max(HalfSine, 1.e-9);
            Out[AnkleUp + AngleOffset] = FootRotation.X * AnkleScale;
            Out[AnkleTilt + AngleOffset] = FMath::Abs(FootRotation.Y * AnkleScale);
            Out[AnkleTurn + AngleOffset] = FMath::Abs(FootRotation.Z * AnkleScale);
        }
        return Out;
    }
}

FString JJAnimReviewJointRange::Measure(const FJJReviewPoseData& Pose, int32 Count, const FString& Standard,
    const TMap<FName, FTransform>& ReferencePose, TArray<FJoint>& Joints)
{
    using namespace JJAnimReviewJointRangePrivate;
    Joints.Reset();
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
        return TEXT("No joint standard selected");
    }

    FBonePose Reference;
    TStaticArray<int32, BoneCount> BoneIndices;
    TArray<FString> Missing;
    for (int32 Index = 0; Index < BoneCount; ++Index)
    {
        const FName Name = BoneNames[Index];
        const FTransform* Transform = ReferencePose.Find(Name);
        BoneIndices[Index] = Pose.BoneNames.IndexOfByKey(Name);
        if (!Transform || BoneIndices[Index] == INDEX_NONE)
        {
            Missing.Add(Name.ToString());
            continue;
        }
        Reference[Index] = *Transform;
    }
    if (!Missing.IsEmpty())
    {
        return TEXT("Missing required bones: ") + FString::Join(Missing, TEXT(", "));
    }

    const FAngles ReferenceAngles = Angles(Reference, Reference);
    Joints.Reserve(TotalMeasureCount);
    for (int32 Index = 0; Index < TotalMeasureCount; ++Index)
    {
        const bool bRight = Index >= MeasureCount;
        const FLimit& Limit = Limits[bRight ? Index - SideMeasureCount : Index];
        const FBounds& Bounds = Limit.Bounds[StandardIndex];
        const FName Bone = BoneNames[Limit.Bone + (bRight ? SideBoneCount : 0)];
        const double Angle = ReferenceAngles[Index];
        if (Angle < Bounds.Min || Angle > Bounds.Max)
        {
            Joints.Reset();
            const TCHAR* Direction = Angle < Bounds.Min ? Limit.LowDirection : Limit.HighDirection;
            return FString::Printf(TEXT("Reference pose out of range: %s %s %s %.3fdeg (range %d to %d)"),
                *Bone.ToString(), Limit.Name, Direction ? Direction : TEXT(""), Angle, Bounds.Min, Bounds.Max);
        }

        FJoint& Joint = Joints.AddDefaulted_GetRef();
        Joint.Bone = Bone;
        Joint.Name = Limit.Name;
        Joint.LowDirection = Limit.LowDirection;
        Joint.HighDirection = Limit.HighDirection;
        Joint.Minimum = Bounds.Min;
        Joint.Maximum = Bounds.Max;
        Joint.bTightSlack = Limit.bTightSlack || Standard == TEXT("machine");
        Joint.Angles.Reserve(Count);
    }

    for (int32 Index = 0; Index < Count; ++Index)
    {
        FBonePose Sample;
        for (int32 BoneIndex = 0; BoneIndex < BoneCount; ++BoneIndex)
        {
            Sample[BoneIndex] = Pose.Samples[Index].ComponentTransforms[BoneIndices[BoneIndex]].ToTransform();
        }
        const FAngles SampleAngles = Angles(Sample, Reference);
        for (int32 MeasureIndex = 0; MeasureIndex < TotalMeasureCount; ++MeasureIndex)
        {
            Joints[MeasureIndex].Angles.Add(SampleAngles[MeasureIndex]);
        }
    }
    return FString();
}

FString JJAnimReviewJointRange::DescribeDirection(const FJoint& Joint, bool bUpper)
{
    const int32 Bound = bUpper ? Joint.Maximum : Joint.Minimum;
    const TCHAR* Direction = bUpper ? Joint.HighDirection : Joint.LowDirection;
    return FString::Printf(TEXT("%s %s(기준 %d)"), Joint.Name, Direction, Bound);
}
