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

struct FJJReviewResolvedTargets
{
    TArray<FJJReviewResolvedBox> Boxes;
    TArray<FJJReviewBoxRule> Rules;
};

namespace JJAnimReviewTargets
{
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
