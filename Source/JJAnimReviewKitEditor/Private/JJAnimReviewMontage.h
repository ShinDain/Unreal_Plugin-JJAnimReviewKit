#pragma once

#include "JJAnimReviewTargets.h"

class UAnimMontage;

// Only value data crosses from the engine adapter into the boundary calculation.
struct FJJReviewMontageSegment
{
    FString Clip;
    FString SkipReason;
    double Start = 0;
    double End = 0;
    double ClipStart = 0;
    double ClipEnd = 0;
    double PlayRate = 1;
    double FrameRate = 0;
    int32 Loops = 1;
};

struct FJJReviewMontageSection
{
    FName Name;
    FName Next;
    double Start = 0;
    double End = 0;
};

struct FJJReviewMontageTrack
{
    FName Slot;
    TArray<FJJReviewMontageSegment> Segments;
};

struct FJJReviewMontageBoundary
{
    int32 Before = INDEX_NONE;
    int32 After = INDEX_NONE;
    double BeforeTime = 0;
    double AfterTime = 0;
    bool bReference = false;
    bool bGap = false;
};

struct FJJReviewMontageJump
{
    FName RotationBone;
    FName PositionBone;
    bool bCompared = false;
    double Rotation = 0;
    double Position = 0;
};

struct FJJReviewMontageReport
{
    FString Name;
    FString Asset;
    double Duration = 0;
    int32 Sections = 0;
    int32 Slots = 0;
    int32 Passed = 0;
    TArray<FString> Failures;
    TArray<FString> References;
    TArray<FString> Skipped;
    TArray<FString> Composition;
    TArray<FString> Notifies;
};

namespace JJAnimReviewMontage
{
    constexpr double RotationThreshold = 15;
    constexpr double PositionThreshold = 5;
    TArray<FJJReviewMontageBoundary> Boundaries(const FJJReviewMontageTrack& Track,
        const TArray<FJJReviewMontageSection>& Sections);
    int32 SegmentAt(const FJJReviewMontageTrack& Track, double Time, bool bBefore);
    FJJReviewMontageJump Compare(const FJJReviewPoseData& Before, double BeforeTime, double BeforeInnerTime,
        const FJJReviewRootPolicy& BeforeRoot, const FJJReviewPoseData& After, double AfterTime,
        double AfterInnerTime, const FJJReviewRootPolicy& AfterRoot, const TArray<FString>& IgnoredBones);
    FString Markdown(const FJJReviewMontageReport& Report);
}

namespace JJAnimReviewMontageCompat
{
    UAnimMontage* LoadMontage(const FString& Asset);
    bool Review(UAnimMontage* Montage, const FString& Profile, FJJReviewMontageReport& Report, FString& Error);
}
