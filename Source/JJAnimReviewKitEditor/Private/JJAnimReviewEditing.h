#pragma once

#include "JJAnimReviewTypes.h"

enum class EJJReviewEditTarget
{
    First,
    Last,
    Append
};

namespace JJAnimReviewEditing
{
    EJJReviewEditTarget EditTarget(const FJJReviewAnnotation& Note);
    FJJReviewReply EditableMessage(const FJJReviewAnnotation& Note);
    bool SameEditTarget(const FJJReviewAnnotation& A, const FJJReviewAnnotation& B);
    bool Apply(FJJReviewBundle& Bundle, FJJReviewAnnotation Annotation, const FString& Operation, FString& Error);
    TArray<FJJReviewPoseDifference> PoseInstructions(const FJJReviewPoseData& Original,
        const FJJReviewPoseSample& Preview,
        double TranslationThreshold = 0.1, double RotationThreshold = 0.5,
        const TSet<FName>* ModifiedBones = nullptr);
    TArray<FJJReviewPoseResult> PoseResults(const FJJReviewPoseData& Original, const FJJReviewPoseSample& Preview);
}
