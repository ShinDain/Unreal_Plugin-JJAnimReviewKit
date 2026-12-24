#pragma once

#include "JJAnimReviewTypes.h"
#include "JJAnimReviewNotes.h"
#include "JJAnimReviewTargetTypes.h"
#include "Serialization/Archive.h"

// Request-owned file lock. Only this layer mutates bundle files.
class FJJAnimReviewStore
{
public:
    ~FJJAnimReviewStore();
    static bool ResolveOutputRoot(const FString& Requested, FString& Output, FString& Error);
    static bool ScanLatest(const FString& OutputRoot, TArray<FJJReviewBundle>& Bundles, int32& Unreadable, FString& Error);
    bool Open(const FString& OutputRoot, const FString& Asset, FString& Error);
    bool OpenReadOnly(const FString& OutputRoot, const FString& Asset, FString& Error);
    bool ReadTakes(TArray<FJJReviewBundle>& Takes, FString& Error);
    bool ReadBrief(FJJReviewBrief& Brief, FString& Error) const;
    bool SaveBrief(const FJJReviewBrief& Brief, FString& Error) const;
    bool ReadDrafts(FJJReviewDrafts& Drafts, FString& Error) const;
    bool SaveDraft(const FJJReviewDraft& Draft, FString& Error) const;
    bool SaveMontage(const FString& Markdown, FString& Error) const;
    bool ReadClip(FJJReviewClipInfo& Clip, FString& Error) const;
    bool SaveClip(const FJJReviewClipInfo& Clip, FString& Error) const;
    bool ReadTargets(FJJReviewTargets& Targets, FString& Error, const FString& Take = FString()) const;
    bool SaveTargets(const FJJReviewTargets& Targets, FString& Error, const FString& Take = FString()) const;
    void ReadAnnotationFrames(const FJJReviewBundle& Bundle, TMap<FString, int32>& LastFrames,
        const FJJReviewPoseData* CurrentPose = nullptr) const;
    bool ReadPose(const FJJReviewBundle& Bundle, FJJReviewPoseData& Pose, FString& Error) const;
    bool Save(const FJJReviewBundle& Bundle, const FJJReviewPoseData& Pose, FString& Error, const FString& TargetLine = FString());
    void Prune(const TArray<FJJReviewBundle>& Takes, TArray<FString>& Warnings);
    bool ImportImage(FJJReviewAnnotation& Annotation, const FString& Source, FString& Error);
    bool ImportImage(FJJReviewAnnotation& Annotation, const FJJReviewNewImage& Source, FString& Error);
    void RemoveImportedImages(const TArray<FString>& Images) const;
    FString GetImagePath(const FString& Relative) const;
    FString GetTakeDirectory(const FString& Take) const;

private:
    void ReleaseWriteLock();
    bool Recover(const FString& Directory, FString& Error);
    bool IsOwnedTake(const FString& Directory) const;
    FString AssetDirectory;
    FString CanonicalAsset;
    TUniquePtr<FArchive> WriteLock;
    bool bReadOnly = true;
};
