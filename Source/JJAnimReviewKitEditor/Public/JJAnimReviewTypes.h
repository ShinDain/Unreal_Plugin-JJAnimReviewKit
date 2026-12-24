#pragma once

#include "CoreMinimal.h"
#include "JJAnimReviewProfile.h"
#include "JJAnimReviewTypes.generated.h"

// JSON uses lowerCamelCase property names; distances cm, angles degrees, time seconds.
USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewVector
{
    GENERATED_BODY()

    UPROPERTY()
    double X = 0.0;

    UPROPERTY()
    double Y = 0.0;

    UPROPERTY()
    double Z = 0.0;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewTransform
{
    GENERATED_BODY()

    UPROPERTY()
    FJJReviewVector TranslationCm;

    // X = roll, Y = pitch, Z = yaw.
    UPROPERTY()
    FJJReviewVector RotationDegrees;

    UPROPERTY()
    FJJReviewVector Scale;

    static FJJReviewTransform FromTransform(const FTransform& Transform);
    FTransform ToTransform() const;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewPoseSample
{
    GENERATED_BODY()

    UPROPERTY()
    double TimeSeconds = 0.0;

    UPROPERTY()
    int32 SourceFrame = 0;

    UPROPERTY()
    TArray<FJJReviewTransform> ComponentTransforms;

    // Cumulative Raw root change relative to time 0, in the initial root frame.
    UPROPERTY()
    FJJReviewTransform RootMotion;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewPoseData
{
    GENERATED_BODY()

    UPROPERTY()
    int32 SchemaVersion = 2;

    UPROPERTY()
    FString ContentId;

    UPROPERTY()
    FString SamplingPolicy = TEXT("raw_source_frames_v1");

    UPROPERTY()
    double DurationSeconds = 0.0;

    UPROPERTY()
    int32 RateNumerator = 30;

    UPROPERTY()
    int32 RateDenominator = 1;

    UPROPERTY()
    TArray<FName> BoneNames;

    UPROPERTY()
    TArray<int32> ParentIndices;

    UPROPERTY()
    TArray<double> NotifyTimesSeconds;

    UPROPERTY()
    TArray<FJJReviewPoseSample> Samples;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewCheckResult
{
    GENERATED_BODY()

    UPROPERTY()
    FString Check;

    // not_run, passed, warning, failed, skipped
    UPROPERTY()
    FString Status = TEXT("not_run");

    UPROPERTY()
    FName Bone;

    UPROPERTY()
    int32 StartFrame = 0;

    UPROPERTY()
    int32 EndFrame = 0;

    UPROPERTY()
    double Measured = 0.0;

    UPROPERTY()
    double Threshold = 0.0;

    UPROPERTY()
    FString Unit;

    UPROPERTY()
    FString Message;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewPoseDifference
{
    GENERATED_BODY()

    UPROPERTY()
    FName Bone;

    UPROPERTY()
    int32 Frame = 0;

    UPROPERTY()
    FJJReviewVector MoveCm;

    UPROPERTY()
    FJJReviewVector RotationAxis;

    UPROPERTY()
    double RotationDegrees = 0.0;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewPoseResult
{
    GENERATED_BODY()

    UPROPERTY()
    FName Bone;

    UPROPERTY()
    FJJReviewVector MoveCm;

    UPROPERTY()
    double BendBefore = -1;

    UPROPERTY()
    double BendAfter = -1;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewTakeDifference
{
    GENERATED_BODY()

    UPROPERTY()
    FString Part;

    UPROPERTY()
    int32 StartFrame = 0;

    UPROPERTY()
    int32 EndFrame = 0;

    UPROPERTY()
    FName Bone;

    UPROPERTY()
    int32 Frame = 0;

    UPROPERTY()
    double MoveCm = 0.0;

    UPROPERTY()
    double RotationDegrees = 0.0;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewReply
{
    GENERATED_BODY()

    UPROPERTY()
    FString Author;

    UPROPERTY()
    FString Take;

    UPROPERTY()
    int32 Frame = -1;

    UPROPERTY()
    int32 EndFrame = -1;

    UPROPERTY()
    FString Text;

    UPROPERTY()
    TArray<FString> Images;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewAnnotation
{
    GENERATED_BODY()

    UPROPERTY()
    FString AnnotationId;

    UPROPERTY()
    FString AuthoredTake;

    UPROPERTY()
    FString AuthoredContentId;

    // open / resolved. Stable ID and origin survive carry-forward.
    UPROPERTY()
    FString Status = TEXT("open");

    UPROPERTY()
    int32 Frame = 0;

    UPROPERTY()
    FName Bone;

    UPROPERTY()
    FString Text;

    UPROPERTY()
    int32 EndFrame = INDEX_NONE;

    UPROPERTY()
    FString GroupName;

    UPROPERTY()
    TArray<FName> Bones;

    // Relative to the asset directory, shared by carried annotations.
    UPROPERTY()
    TArray<FString> Images;

    UPROPERTY()
    TArray<FJJReviewPoseDifference> PoseInstructions;

    UPROPERTY()
    FString Author;

    UPROPERTY()
    TArray<FJJReviewReply> Replies;

    UPROPERTY()
    TArray<FJJReviewPoseResult> PoseResults;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewSkippedCheck
{
    GENERATED_BODY()

    UPROPERTY()
    FString Check;

    UPROPERTY()
    FString Reason;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewBrief
{
    GENERATED_BODY()

    UPROPERTY()
    int32 SchemaVersion = 1;

    UPROPERTY()
    FString Asset;

    UPROPERTY()
    FString Text;

    UPROPERTY()
    TArray<FString> Images;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewDraft
{
    GENERATED_BODY()

    UPROPERTY()
    FString Key;

    UPROPERTY()
    FString Text;

    UPROPERTY()
    FString BaseText;

    UPROPERTY()
    int32 StartFrame = -1;

    UPROPERTY()
    int32 EndFrame = -1;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewDrafts
{
    GENERATED_BODY()

    UPROPERTY()
    int32 SchemaVersion = 1;

    UPROPERTY()
    FString Asset;

    UPROPERTY()
    TArray<FJJReviewDraft> Drafts;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewClipInfo
{
    GENERATED_BODY()

    UPROPERTY()
    int32 SchemaVersion = 2;

    UPROPERTY()
    FString Asset;

    UPROPERTY()
    TArray<FString> Sources;

    UPROPERTY()
    FString Loop = TEXT("auto");

    UPROPERTY()
    TArray<FJJReviewSkippedCheck> SkipChecks;

    UPROPERTY()
    FString JointStandard = TEXT("auto");
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewFinding
{
    GENERATED_BODY()

    UPROPERTY()
    FString Check;

    UPROPERTY()
    FName Bone;

    UPROPERTY()
    FString Unit;

    UPROPERTY()
    FString Axis;

    UPROPERTY()
    FString Severity;

    UPROPERTY()
    int32 RangeCount = 0;

    UPROPERTY()
    int32 PeakStartFrame = 0;

    UPROPERTY()
    int32 PeakEndFrame = 0;

    UPROPERTY()
    double Measured = 0.0;

    UPROPERTY()
    double Threshold = 0.0;

    UPROPERTY()
    double SourceMeasured = -1.0;

    UPROPERTY()
    double PreviousMeasured = -1.0;

    UPROPERTY()
    FString State;

    UPROPERTY()
    FString FirstSeenTake;

    UPROPERTY()
    bool bInSource = false;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewBundle
{
    GENERATED_BODY()

    UPROPERTY()
    int32 SchemaVersion = 6;

    UPROPERTY()
    FString Asset;

    UPROPERTY()
    FString Take;

    UPROPERTY()
    int32 TakeNumber = 0;

    UPROPERTY()
    FString ContentId;

    UPROPERTY()
    FString CreatedUtc;

    UPROPERTY()
    FString UpdatedUtc;

    UPROPERTY()
    FString Profile;

    UPROPERTY()
    FJJReviewProfileSettings ProfileSettings;

    UPROPERTY()
    bool bEstimatedProfile = false;

    UPROPERTY()
    FString CheckStatus = TEXT("not_run");

    UPROPERTY()
    TArray<FString> Warnings;

    UPROPERTY()
    TArray<FJJReviewCheckResult> Checks;

    UPROPERTY()
    FJJReviewClipInfo Clip;

    UPROPERTY()
    TArray<FJJReviewFinding> Findings;

    UPROPERTY()
    TArray<FJJReviewTakeDifference> TakeDifferences;

    UPROPERTY()
    TArray<FJJReviewAnnotation> Annotations;

    UPROPERTY()
    TArray<FString> Images;
};
