#pragma once

#include "JJAnimReviewTypes.h"

struct FJJReviewComparison
{
    TArray<FJJReviewTakeDifference> Differences;
    TArray<FString> Warnings;
};

namespace JJAnimReviewComparison
{
    // Component transform interpolation for ghosts.
    FTransform AtTime(const FJJReviewPoseData& Pose, int32 Bone, double Time);
    FJJReviewComparison Compare(const FJJReviewPoseData& Current, const FJJReviewPoseData& Previous,
        const TArray<FString>& IgnoredBones = {});
    FName Part(FName Bone);
}
