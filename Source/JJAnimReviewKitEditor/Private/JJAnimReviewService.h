#pragma once

#include "CoreMinimal.h"
#include "JJAnimReviewCaptureSettings.h"
#include "JJAnimReviewTypes.h"
#include "JJAnimReviewTargetTypes.h"

struct FJJAnimReviewRequest
{
    FString Asset;
    FString Profile;
    FString Output;
    TOptional<FString> Sources;
    TOptional<FString> Loop;
    TOptional<FString> Skip;
    bool bCapture = false;
    FJJReviewCaptureSettings Capture;
};

struct FJJAnimReviewResponse
{
    // 0: completed, 1: checks failed (R1), 2: execution error.
    int32 ExitCode = 2;
    FString TakeDirectory;
    FString Error;
    TArray<FString> Warnings;
};

namespace JJAnimReviewService
{
    bool ReadTargets(const FString& Asset, FJJReviewTargets& Targets, FString& Error);
    bool SaveTargets(const FString& Asset, const FJJReviewTargets& Expected, const FJJReviewTargets& Targets, FString& Error);
    FJJAnimReviewResponse Run(const FJJAnimReviewRequest& Request);
    bool ReadLatest(const FString& Asset, FJJReviewBundle& Bundle, TArray<FJJReviewBundle>& Takes, FString& Error);
    // Read-only pose of one retained take (default output folder) for the R4 wire ghost.
    bool ReadTakePose(const FString& Asset, const FString& Take, FJJReviewPoseData& Pose, FString& Error);
    bool EditAnnotation(const FString& Asset, const FString& ExpectedContentId,
        FJJReviewAnnotation Annotation, const FString& Operation, FString& Error);
    bool EditAnnotationWithImage(const FString& Asset, const FString& ExpectedContentId,
        FJJReviewAnnotation Annotation, const FString& Operation, const FString& SourceImage, FString& Error);
}
