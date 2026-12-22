#pragma once

#include "JJAnimReviewTargetTypes.h"

struct FJJReviewResolvedBox
{
    FJJReviewBox Box;
    FName Bone;
    FTransform Local = FTransform::Identity;
    FTransform WeaponLocal = FTransform::Identity;
    FString Error;
};

enum class EJJReviewRootLock
{
    None,
    RefPose,
    FirstFrame,
    Zero
};

struct FJJReviewRootPolicy
{
    EJJReviewRootLock Mode = EJJReviewRootLock::None;
    FTransform RefRoot = FTransform::Identity;
};

struct FJJReviewPartnerPose
{
    FJJReviewPoseData Pose;
    FString MeshPath;
    FJJReviewRootPolicy RootPolicy;
    FString Error;
};

using FJJReviewPartnerCache = TMap<FString, TSharedPtr<const FJJReviewPartnerPose>>;

struct FJJReviewResolvedPartner
{
    FJJReviewPartner Partner;
    TSharedPtr<const FJJReviewPartnerPose> Data;
    FName Bone;
    FTransform SocketLocal = FTransform::Identity;
    FString Error;
};

struct FJJReviewPartnerFrame
{
    FTransform Component = FTransform::Identity;
    TArray<FTransform> Bones;
    bool bValid = false;
};

struct FJJReviewSceneFrame
{
    FTransform MyComponent = FTransform::Identity;
    FJJReviewPoseSample MyPose;
    TArray<FJJReviewPartnerFrame> Partners;
    bool bValid = true;
};

struct FJJReviewResolvedTargets
{
    TArray<FJJReviewResolvedBox> Boxes;
    TArray<FJJReviewBoxRule> Rules;
    TArray<FJJReviewResolvedPartner> Partners;
    TArray<FJJReviewDistanceRule> DistanceRules;
    FJJReviewRootPolicy MyRootPolicy;
};

namespace JJAnimReviewTargets
{
    FTransform Offset(const FJJReviewVector& Location, const FJJReviewVector& Rotation);
    FTransform Attach(const FJJReviewPartner& Partner, const FTransform& Socket, const FTransform& Basis);
    void SolveAttachment(FJJReviewPartner& Partner, const FTransform& Component, const FTransform& Socket, const FTransform& Basis);
    bool RootLock(const FJJReviewRootPolicy& Policy, const FJJReviewPoseData& Pose, double Time,
        FTransform& RawRoot, FTransform& LockedRoot);
    int32 PartnerIndex(const FJJReviewResolvedTargets& Targets, const FString& Name);
    FJJReviewSceneFrame SceneFrame(const FJJReviewResolvedTargets& Targets, const FJJReviewPoseData& Pose,
        const FJJReviewPoseSample& Sample, bool bLockMyRoot = true);
    bool SceneAnchor(const FJJReviewResolvedTargets& Targets, const FJJReviewResolvedBox& Box,
        const FJJReviewPoseData& Pose, const FJJReviewSceneFrame& Frame, FTransform& Transform);
    bool DistancePoints(const FJJReviewResolvedTargets& Targets, const FJJReviewDistanceRule& Rule,
        const FJJReviewPoseData& Pose, const FJJReviewSceneFrame& Frame, FVector& MyPoint, FVector& PartnerPoint);
    bool Applies(const FJJReviewDistanceRule& Rule, int32 Frame);
    bool ValidateTargets(const FJJReviewTargets& Targets, const FString& Asset, FString& Error);
    bool Equal(const FJJReviewTargets& A, const FJJReviewTargets& B);
    bool IsTargetCheck(const FString& Check);
    FVector Vector(const FJJReviewVector& Value);
    FJJReviewVector Vector(const FVector& Value);
    FTransform BoxTransform(const FJJReviewBox& Box, const FTransform& Anchor);
    bool AnchorTransform(const FJJReviewResolvedBox& Box, const FJJReviewPoseData& Pose,
        const FJJReviewPoseSample& Sample, FTransform& Transform);
    double Gap(const FTransform& Box, const FVector& Size, const FVector& Bone, const FJJReviewBoxRule& Rule);
    bool Violates(const FTransform& Box, const FVector& Size, const FVector& Bone, const FJJReviewBoxRule& Rule);
    bool Applies(const FJJReviewBoxRule& Rule, int32 Frame);
    bool BoxFailed(const FJJReviewResolvedTargets& Targets, const FJJReviewResolvedBox& Box,
        const FJJReviewPoseData& Pose, const FJJReviewPoseSample& Sample, const FTransform& Transform);
    TArray<FJJReviewCheckResult> Evaluate(const FJJReviewResolvedTargets& Targets, const FJJReviewPoseData& Pose,
        const TArray<FJJReviewSkippedCheck>& Skips, TArray<FString>& Warnings);
    FString TargetLine(const FJJReviewTargets& Targets);
    TArray<FVector> Corners(const FTransform& Transform, const FVector& Size);
}
