#pragma once

#include "CoreMinimal.h"
#include "JJAnimReviewCaptureSettings.h"
#include "JJAnimReviewTypes.h"
#include "JJAnimReviewNotes.h"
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
    TOptional<FString> Notes;
    TOptional<FString> JointStandard;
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
    bool ReadBrief(const FString& Asset, FJJReviewBrief& Brief, FString& Error);
    bool SaveBrief(const FString& Asset, const FJJReviewBrief& Expected, const FJJReviewBrief& Brief,
        const TArray<FJJReviewNewImage>& NewImages, FString& Error);
    bool ReadTargets(const FString& Asset, FJJReviewTargets& Targets, FString& Error);
    bool SaveTargets(const FString& Asset, const FJJReviewTargets& Expected, const FJJReviewTargets& Targets, FString& Error);
    FJJAnimReviewResponse Run(const FJJAnimReviewRequest& Request);
    bool ReadLatest(const FString& Asset, FJJReviewBundle& Bundle, TArray<FJJReviewBundle>& Takes, FString& Error);
    // Read-only pose of one retained take (default output folder) for the R4 wire ghost.
    bool ReadTakePose(const FString& Asset, const FString& Take, FJJReviewPoseData& Pose, FString& Error);
    bool EditAnnotation(const FString& Asset, const FString& ExpectedContentId,
        FJJReviewAnnotation Annotation, const FString& Operation, FString& Error);
    bool EditAnnotationWithImages(const FString& Asset, const FString& ExpectedContentId,
        FJJReviewAnnotation Annotation, const FString& Operation, const TArray<FJJReviewNewImage>& Images, FString& Error);
    bool EditAnnotationWithImage(const FString& Asset, const FString& ExpectedContentId,
        FJJReviewAnnotation Annotation, const FString& Operation, const FString& SourceImage, FString& Error);
}
