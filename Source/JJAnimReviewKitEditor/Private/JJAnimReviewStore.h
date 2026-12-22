#pragma once

#include "JJAnimReviewTypes.h"
#include "JJAnimReviewTargetTypes.h"
#include "Serialization/Archive.h"

// Request-owned file lock. Only this layer mutates bundle files.
class FJJAnimReviewStore
{
public:
    ~FJJAnimReviewStore();
    static bool ResolveOutputRoot(const FString& Requested, FString& Output, FString& Error);
    bool Open(const FString& OutputRoot, const FString& Asset, FString& Error);
    bool OpenReadOnly(const FString& OutputRoot, const FString& Asset, FString& Error);
    bool ReadTakes(TArray<FJJReviewBundle>& Takes, FString& Error);
    bool ReadClip(FJJReviewClipInfo& Clip, FString& Error) const;
    bool SaveClip(const FJJReviewClipInfo& Clip, FString& Error) const;
    bool ReadTargets(FJJReviewTargets& Targets, FString& Error, const FString& Take = FString()) const;
    bool SaveTargets(const FJJReviewTargets& Targets, FString& Error, const FString& Take = FString()) const;
    bool ReadPose(const FJJReviewBundle& Bundle, FJJReviewPoseData& Pose, FString& Error) const;
    bool Save(const FJJReviewBundle& Bundle, const FJJReviewPoseData& Pose, FString& Error, const FString& TargetLine = FString());
    void Prune(const TArray<FJJReviewBundle>& Takes, TArray<FString>& Warnings);
    bool ImportImage(FJJReviewAnnotation& Annotation, const FString& Source, FString& Error);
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
