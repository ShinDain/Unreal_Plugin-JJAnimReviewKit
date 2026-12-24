#pragma once

#include "JJAnimReviewTypes.h"
#include "JJAnimReviewTargetTypes.h"
#include "JsonObjectConverter.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

struct FJJReviewSummaryContext
{
    FJJReviewBrief Brief;
    bool bBriefReadFailed = false;
    TMap<FString, int32> LastFrames;
};

// Engine-object/render independent seams for Claude's synthetic-data tests.
namespace JJAnimReviewModel
{
    bool ValidateJsonShape(const TSharedPtr<FJsonObject>& Object, const UStruct* Type, FString& Error);
    bool PrepareJson(const TSharedPtr<FJsonObject>& Object, const UStruct* Type, FString& Error);
    bool ProfileFromJson(const FString& Json, const FString& Skeleton, FJJReviewProfileSettings& Settings, FString& Error);
    bool ValidateBrief(const FJJReviewBrief& Brief, const FString& Asset, FString& Error);
    bool EqualBrief(const FJJReviewBrief& A, const FJJReviewBrief& B);
    bool ValidateDrafts(const FJJReviewDrafts& Drafts, const FString& Asset, FString& Error);
    bool ValidateClip(const FJJReviewClipInfo& Clip, const FString& Asset, FString& Error);
    bool IsJointStandard(const FString& Value, bool bAllowAuto = false);
    const FString& ResolveJointStandard(const FJJReviewProfileSettings& Profile, const FJJReviewClipInfo& Clip);

    template<typename T>
    bool ToJson(const T& Value, FString& Json)
    {
        return FJsonObjectConverter::UStructToJsonObjectString(Value, Json);
    }

    template<typename T>
    bool FromJson(const FString& Json, T& Value, FString& Error)
    {
        FText Reason;
        TSharedPtr<FJsonObject> Object;
        const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
        if (!FJsonSerializer::Deserialize(Reader, Object) || !Object)
        {
            if (Error.IsEmpty())
            {
                Error = TEXT("Invalid JSON object");
            }
            return false;
        }
        if (!PrepareJson(Object, T::StaticStruct(), Error)
            || !ValidateJsonShape(Object, T::StaticStruct(), Error))
        {
            return false;
        }
        if (!FJsonObjectConverter::JsonObjectToUStruct(Object.ToSharedRef(), T::StaticStruct(), &Value, 0, 0, true, &Reason))
        {
            Error = Reason.ToString();
            return false;
        }
        return true;
    }

    TOptional<int32> LastFrame(double Duration, int32 Numerator, int32 Denominator);
    TOptional<int32> LastFrameFromPosePrefix(const FString& Prefix);
    bool ParseTakeName(const FString& Name, int32& Number);
    TArray<FString> SortTakeNames(const TArray<FString>& Names);
    FString AssetDirectoryKey(const FString& CanonicalObjectPath);
    bool ComputeContentId(const FJJReviewPoseData& Pose, FString& ContentId, FString& Error);
    bool ValidateBundle(const FJJReviewBundle& Bundle, FString& Error);
    void SelectTake(FJJReviewBundle& NewBundle, const FJJReviewBundle* Latest, const FString& UtcNow);
    TArray<int32> SelectPrunableTakes(const TArray<FJJReviewBundle>& Takes, int32 KeepCount = 10);
    bool SetAnnotationState(TArray<FJJReviewBundle>& Takes, const FString& AnnotationId, const FString& Status);
    FString MakeMarkdown(const FJJReviewBundle& Bundle, const FString& TargetLine = FString(),
        const FJJReviewSummaryContext& Context = FJJReviewSummaryContext());
}
