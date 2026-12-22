#pragma once

#include "JJAnimReviewTypes.h"

namespace JJAnimReviewFindings
{
    bool IsIgnoredBone(FName Bone, const TArray<FString>& Patterns);
    TArray<FJJReviewFinding> Group(const TArray<FJJReviewCheckResult>& Checks);
    bool IsWorse(double Current, double Baseline, const FString& Unit);
    void Compare(TArray<FJJReviewFinding>& Current, const TArray<FJJReviewFinding>& Sources,
        const TArray<FJJReviewFinding>* Previous, const FJJReviewBundle* PreviousBundle, const FString& Take);
    FString CheckStatus(const TArray<FJJReviewFinding>& Findings, const TArray<FJJReviewCheckResult>& Checks);
}
