#pragma once

#include "JJAnimReviewTypes.h"

// Plain inputs: adapters resolve asset metadata, synthetic callers supply it directly.
struct FJJReviewJoint
{
    FName Child;
    FName Parent;
    FTransform ChildFrame = FTransform::Identity;
    FTransform ParentFrame = FTransform::Identity;
    FVector LimitsDegrees = FVector::ZeroVector; // twist, swing1, swing2
    FIntVector Motion = FIntVector::ZeroValue; // 0 free, 1 limited, 2 locked
};

struct FJJReviewSocket
{
    FName Socket;
    FName Parent;
    FName Target;
    FTransform Local = FTransform::Identity;
};

struct FJJReviewLimb
{
    FName Upper;
    FName Middle;
    FName End;
    FVector Axis = FVector::ZeroVector;
    double ReferenceBendDegrees = 0;
};

struct FJJReviewBodyShape
{
    FVector Start = FVector::ZeroVector;
    FVector End = FVector::ZeroVector;
    double Radius = 0;
};

struct FJJReviewBodyShapePair
{
    FJJReviewBodyShape First;
    FJJReviewBodyShape Second;
    double ReferenceOverlap = 0;
};

struct FJJReviewBodyPair
{
    FName FirstBone;
    FName SecondBone;
    TArray<FJJReviewBodyShapePair> Shapes;
};

struct FJJReviewCheckContext
{
    bool bLooping = false;
    TArray<FJJReviewSkippedCheck> SkipChecks;
    TArray<FJJReviewJoint> Joints;
    TArray<FJJReviewSocket> Sockets;
    TArray<FString> Warnings;
    TArray<FJJReviewLimb> Limbs;
    TArray<FJJReviewBodyPair> BodyPairs;
    FString JointStandard = TEXT("none");
    TMap<FName, FTransform> ReferencePose;
    TMap<FName, TArray<FJJReviewBodyShape>> WeaponBodyShapes;
    bool bHasWeaponPhysicsAsset = false;
};

namespace JJAnimReviewChecks
{
    using FSegmentDistance = double (*)(const FVector&, const FVector&, const FVector&, const FVector&);

    double BendDegrees(const FVector& U, const FVector& V);
    double OverlapDepth(const FJJReviewBodyShape& First, const FTransform& FirstBone,
        const FJJReviewBodyShape& Second, const FTransform& SecondBone, FSegmentDistance MeasureDistance = nullptr);

    // Full content identity still uses all frames; expensive checks cap at 10000 samples.
    TArray<FJJReviewCheckResult> Evaluate(const FJJReviewPoseData& Pose,
        const FJJReviewProfileSettings& Profile, const FJJReviewCheckContext& Context);
}
