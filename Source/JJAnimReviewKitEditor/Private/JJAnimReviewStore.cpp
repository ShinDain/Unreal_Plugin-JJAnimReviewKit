#include "JJAnimReviewStore.h"
#include "JJAnimReviewTargets.h"

#include "JJAnimReviewModel.h"
#include "JJAnimReviewNotes.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Windows/WindowsHWrapper.h"

namespace JJAnimReviewStorePrivate
{
    FString RecoveryHint(const FString& Directory)
    {
        return TEXT(" Manual recovery: move this take folder outside the asset directory (preserve it, do not delete it), then run the review again: ")
            + Directory;
    }

    const TCHAR* const CoreFiles[] =
    {
        TEXT("pose.json"), TEXT("review.md"), TEXT("review.json")
    };

    FString FullPath(const FString& Input)
    {
        FString Result = FPaths::ConvertRelativePathToFull(Input);
        FPaths::NormalizeDirectoryName(Result);
        FPaths::CollapseRelativeDirectories(Result);
        return Result;
    }

    bool SaveText(const FString& Path, const FString& Text)
    {
        return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }

    bool Copy(const FString& Destination, const FString& Source)
    {
        return IFileManager::Get().Copy(*Destination, *Source, true, false, false) == COPY_OK;
    }

    bool ReadAssetIdentity(const FString& Path, FString& Asset)
    {
        FString Json;
        TSharedPtr<FJsonObject> Object;
        return FFileHelper::LoadFileToString(Json, *Path)
            && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object)
            && Object && Object->TryGetStringField(TEXT("asset"), Asset);
    }

    bool ReadReview(const FString& Path, FJJReviewBundle& Bundle, FString& Error)
    {
        FString Json;
        return FFileHelper::LoadFileToString(Json, *Path)
            && JJAnimReviewModel::FromJson(Json, Bundle, Error)
            && JJAnimReviewModel::ValidateBundle(Bundle, Error);
    }

    bool HasPendingWrite(const FString& Directory)
    {
        return IFileManager::Get().FileExists(*(Directory / TEXT(".transaction")))
            || IFileManager::Get().FileExists(*(Directory / TEXT(".uncommitted")));
    }
}

FJJAnimReviewStore::~FJJAnimReviewStore()
{
    ReleaseWriteLock();
}

void FJJAnimReviewStore::ReleaseWriteLock()
{
    if (WriteLock)
    {
        WriteLock.Reset();
        IFileManager::Get().Delete(*(AssetDirectory / TEXT(".writer.lock")), false, false, true);
    }
}

bool FJJAnimReviewStore::ResolveOutputRoot(const FString& Requested, FString& Output, FString& Error)
{
    using namespace JJAnimReviewStorePrivate;
    const FString Allowed = FullPath(FPaths::ProjectSavedDir() / TEXT("JJAnimReview"));
    Output = Allowed;
    if (!Requested.IsEmpty())
    {
        Output = FullPath(FPaths::IsRelative(Requested) ? Allowed / Requested : Requested);
    }
    if (!Output.Equals(Allowed, ESearchCase::IgnoreCase) && !FPaths::IsUnderDirectory(Output, Allowed))
    {
        Error = TEXT("Output must remain inside Project/Saved/JJAnimReview");
        return false;
    }
    return true;
}

bool FJJAnimReviewStore::ScanLatest(const FString& OutputRoot, TArray<FJJReviewBundle>& Bundles,
    int32& Unreadable, FString& Error)
{
    using namespace JJAnimReviewStorePrivate;

    Bundles.Reset();
    Unreadable = 0;
    FString Root;
    if (!ResolveOutputRoot(OutputRoot, Root, Error))
    {
        return false;
    }

    TArray<FString> AssetFolders;
    IFileManager::Get().FindFiles(AssetFolders, *(Root / TEXT("*")), false, true);
    for (const FString& Folder : AssetFolders)
    {
        const FString AssetPath = Root / Folder;
        TArray<FString> Takes;
        IFileManager::Get().FindFiles(Takes, *(AssetPath / TEXT("take_*")), false, true);
        FString Latest;
        int32 LatestNumber = 0;
        for (const FString& Take : Takes)
        {
            int32 Number = 0;
            if (JJAnimReviewModel::ParseTakeName(Take, Number) && Number > LatestNumber)
            {
                Latest = Take;
                LatestNumber = Number;
            }
        }
        if (Latest.IsEmpty())
        {
            continue;
        }

        const FString Directory = AssetPath / Latest;
        FJJReviewBundle Bundle;
        FString ReadError;
        if (HasPendingWrite(Directory)
            || !ReadReview(Directory / TEXT("review.json"), Bundle, ReadError)
            || HasPendingWrite(Directory)
            || Bundle.Take != Latest
            || !JJAnimReviewModel::AssetDirectoryKey(Bundle.Asset).Equals(Folder, ESearchCase::IgnoreCase))
        {
            ++Unreadable;
            continue;
        }

        Bundles.Add(MoveTemp(Bundle));
    }
    return true;
}

bool FJJAnimReviewStore::Open(const FString& OutputRoot, const FString& Asset, FString& Error)
{
    ReleaseWriteLock();
    bReadOnly = false;
    FString CheckedRoot;
    if (!ResolveOutputRoot(OutputRoot, CheckedRoot, Error))
    {
        return false;
    }
    CanonicalAsset = Asset;
    AssetDirectory = CheckedRoot / JJAnimReviewModel::AssetDirectoryKey(Asset);
    if (!IFileManager::Get().MakeDirectory(*AssetDirectory, true))
    {
        Error = TEXT("Cannot create output directory: ") + AssetDirectory;
        return false;
    }
    // Win64 file writer opens with no sharing (no FILEWRITE_AllowRead).
    // Existing stale lock files are harmless: the OS handle owns the lock.
    WriteLock.Reset(IFileManager::Get().CreateFileWriter(*(AssetDirectory / TEXT(".writer.lock"))));
    if (!WriteLock)
    {
        Error = TEXT("Another process owns this asset bundle, or output is not writable: ") + AssetDirectory;
        return false;
    }
    return true;
}

bool FJJAnimReviewStore::OpenReadOnly(const FString& OutputRoot, const FString& Asset, FString& Error)
{
    ReleaseWriteLock();
    bReadOnly = true;
    FString CheckedRoot;
    if (!ResolveOutputRoot(OutputRoot, CheckedRoot, Error))
    {
        return false;
    }
    CanonicalAsset = Asset;
    AssetDirectory = CheckedRoot / JJAnimReviewModel::AssetDirectoryKey(Asset);
    return true;
}

FString FJJAnimReviewStore::GetTakeDirectory(const FString& Take) const
{
    return AssetDirectory / Take;
}

bool FJJAnimReviewStore::IsOwnedTake(const FString& Directory) const
{
    const FString Full = JJAnimReviewStorePrivate::FullPath(Directory);
    const FString Name = FPaths::GetCleanFilename(Full);
    int32 Number = 0;
    return FPaths::GetPath(Full).Equals(AssetDirectory, ESearchCase::IgnoreCase)
        && JJAnimReviewModel::ParseTakeName(Name, Number);
}

bool FJJAnimReviewStore::Recover(const FString& Directory, FString& Error)
{
    using namespace JJAnimReviewStorePrivate;
    const FString Marker = Directory / TEXT(".transaction");
    if (!IFileManager::Get().FileExists(*Marker))
    {
        return true;
    }
    FString Kind;
    if (!IsOwnedTake(Directory) || !FFileHelper::LoadFileToString(Kind, *Marker)
        || (Kind != TEXT("existing") && Kind != TEXT("new")))
    {
        Error = TEXT("Invalid transaction marker; preserve files for manual recovery: ") + Directory;
        return false;
    }
    for (const TCHAR* File : CoreFiles)
    {
        const FString FinalPath = Directory / File;
        if (Kind == TEXT("existing"))
        {
            if (!Copy(FinalPath, FinalPath + TEXT(".previous")))
            {
                Error = TEXT("Cannot restore interrupted bundle transaction: ") + FinalPath;
                return false;
            }
        }
        else if (!IFileManager::Get().Delete(*FinalPath, false, false, true))
        {
            Error = TEXT("Cannot remove incomplete new-take file: ") + FinalPath;
            return false;
        }
    }
    if (!IFileManager::Get().Delete(*Marker, true, false, true))
    {
        Error = TEXT("Cannot finish transaction recovery: ") + Marker;
        return false;
    }
    return true;
}

bool FJJAnimReviewStore::ReadTakes(TArray<FJJReviewBundle>& Takes, FString& Error)
{
    Takes.Reset();
    TArray<FString> Directories;
    IFileManager::Get().FindFiles(Directories, *(AssetDirectory / TEXT("take_*")), false, true);
    for (const FString& Name : Directories)
    {
        const FString Directory = GetTakeDirectory(Name);
        if (!IsOwnedTake(Directory))
        {
            continue;
        }
        const FString ReviewPath = Directory / TEXT("review.json");
        const bool bInterrupted = IFileManager::Get().FileExists(*(Directory / TEXT(".transaction")));
        FString TransactionKind;
        if (bInterrupted)
        {
            FFileHelper::LoadFileToString(TransactionKind, *(Directory / TEXT(".transaction")));
        }
        if (IFileManager::Get().FileExists(*ReviewPath))
        {
            FString ExistingAsset;
            const bool bReadable = JJAnimReviewStorePrivate::ReadAssetIdentity(ReviewPath, ExistingAsset);
            if ((bReadable && !ExistingAsset.Equals(CanonicalAsset, ESearchCase::IgnoreCase))
                || (!bReadable && (!bInterrupted || TransactionKind != TEXT("existing"))))
            {
                Error = TEXT("Asset folder collision or unreadable identity; no recovery/write allowed: ") + ReviewPath;
                return false;
            }
        }
        if (bInterrupted && TransactionKind == TEXT("existing"))
        {
            FString PreviousAsset;
            if (!JJAnimReviewStorePrivate::ReadAssetIdentity(ReviewPath + TEXT(".previous"), PreviousAsset)
                || !PreviousAsset.Equals(CanonicalAsset, ESearchCase::IgnoreCase))
            {
                Error = TEXT("Transaction backup asset identity mismatch; preserve files: ") + Directory;
                return false;
            }
        }
        if (bReadOnly && bInterrupted)
        {
            Error = TEXT("Bundle transaction in progress; retry after the writer finishes: ") + Directory
                + TEXT(". 크래시로 남은 마커라면 같은 에셋의 리뷰를 한 번 다시 실행하면 복구된다.");
            return false;
        }
        if (!bReadOnly && !Recover(Directory, Error))
        {
            Error += JJAnimReviewStorePrivate::RecoveryHint(Directory);
            return false;
        }
        if (!IFileManager::Get().FileExists(*ReviewPath))
        {
            // Staging-only directories have never committed a review.
            if (bInterrupted || IFileManager::Get().FileExists(*(Directory / TEXT(".uncommitted"))))
            {
                continue;
            }
            Error = TEXT("Take is missing review.json: ") + Directory + JJAnimReviewStorePrivate::RecoveryHint(Directory);
            return false;
        }
        FJJReviewBundle Bundle;
        if (!JJAnimReviewStorePrivate::ReadReview(ReviewPath, Bundle, Error))
        {
            Error = TEXT("Cannot read existing take ") + Name + TEXT(": ") + Error
                + JJAnimReviewStorePrivate::RecoveryHint(Directory);
            return false;
        }
        if (!Bundle.Asset.Equals(CanonicalAsset, ESearchCase::IgnoreCase) || Bundle.Take != Name)
        {
            Error = TEXT("Take asset/path identity mismatch: ") + ReviewPath + JJAnimReviewStorePrivate::RecoveryHint(Directory);
            return false;
        }
        Takes.Add(MoveTemp(Bundle));
    }
    Takes.Sort([](const FJJReviewBundle& A, const FJJReviewBundle& B)
    {
        return A.TakeNumber < B.TakeNumber;
    });
    return true;
}

bool FJJAnimReviewStore::ReadBrief(FJJReviewBrief& Brief, FString& Error) const
{
    const FString Path = AssetDirectory / TEXT("brief.json");
    Brief = FJJReviewBrief();
    Brief.Asset = CanonicalAsset;
    if (!IFileManager::Get().FileExists(*Path) && !IFileManager::Get().DirectoryExists(*Path))
    {
        return true;
    }
    FString Json;
    if (!FFileHelper::LoadFileToString(Json, *Path)
        || !JJAnimReviewModel::FromJson(Json, Brief, Error)
        || !JJAnimReviewModel::ValidateBrief(Brief, CanonicalAsset, Error))
    {
        Error = TEXT("Cannot read brief.json: ") + Path + TEXT(" ") + Error;
        return false;
    }
    return true;
}

bool FJJAnimReviewStore::SaveBrief(const FJJReviewBrief& Brief, FString& Error) const
{
    using namespace JJAnimReviewStorePrivate;
    if (!WriteLock || !JJAnimReviewModel::ValidateBrief(Brief, CanonicalAsset, Error))
    {
        return false;
    }
    FJJReviewBrief Existing;
    if (!ReadBrief(Existing, Error))
    {
        return false;
    }
    const FString Path = AssetDirectory / TEXT("brief.json");
    const FString Staged = Path + TEXT(".next");
    FString Json;
    // A51: same-directory atomic replacement, as for clip.json.
    if (!JJAnimReviewModel::ToJson(Brief, Json) || !SaveText(Staged, Json)
        || !MoveFileExW(*Staged, *Path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        Error = TEXT("Cannot save brief.json: ") + Path;
        return false;
    }
    TArray<FString> Files;
    IFileManager::Get().FindFiles(Files, *(AssetDirectory / TEXT("notes/brief/*")), true, false);
    for (const FString& File : Files)
    {
        const FString Relative = TEXT("notes/brief/") + File;
        if (!Brief.Images.Contains(Relative))
        {
            if (!IFileManager::Get().Delete(*(AssetDirectory / Relative), false, false, true))
            {
                Error = TEXT("클립 방향을 저장했지만 사용하지 않는 이미지 정리에 실패했습니다.");
            }
        }
    }
    return true;
}

bool FJJAnimReviewStore::ReadDrafts(FJJReviewDrafts& Drafts, FString& Error) const
{
    const FString Path = AssetDirectory / TEXT("draft.json");
    Drafts = FJJReviewDrafts();
    Drafts.Asset = CanonicalAsset;
    if (!IFileManager::Get().FileExists(*Path) && !IFileManager::Get().DirectoryExists(*Path))
    {
        return true;
    }

    FString Json;
    FString Details;
    FJJReviewDrafts Read;
    if (FFileHelper::LoadFileToString(Json, *Path)
        && JJAnimReviewModel::FromJson(Json, Read, Details)
        && JJAnimReviewModel::ValidateDrafts(Read, CanonicalAsset, Details))
    {
        Drafts = MoveTemp(Read);
        return true;
    }

    // A65: quarantine the unreadable file before accepting any new draft.
    const FString Broken = Path + TEXT(".broken");
    if (!IFileManager::Get().FileExists(*Path)
        || !MoveFileExW(*Path, *Broken, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        Error = TEXT("임시 보관 파일을 읽거나 옮길 수 없습니다. ") + Path + TEXT(" ") + Details;
        return false;
    }
    Error = TEXT("읽을 수 없는 임시 보관 파일을 옮겼습니다. ") + Broken + TEXT(" ") + Details;
    return true;
}

bool FJJAnimReviewStore::SaveDraft(const FJJReviewDraft& Draft, FString& Error) const
{
    using namespace JJAnimReviewStorePrivate;
    FJJReviewDrafts Drafts;
    if (!ReadDrafts(Drafts, Error))
    {
        return false;
    }
    const FString Path = AssetDirectory / TEXT("draft.json");
    const int32 Index = Drafts.Drafts.IndexOfByPredicate([&](const FJJReviewDraft& Item)
    {
        return Item.Key.Equals(Draft.Key, ESearchCase::CaseSensitive);
    });
    if (Draft.Text.IsEmpty())
    {
        if (Index != INDEX_NONE)
        {
            Drafts.Drafts.RemoveAt(Index);
        }
        if (Drafts.Drafts.IsEmpty())
        {
            if (!IFileManager::Get().Delete(*Path, false, false, true))
            {
                Error = TEXT("임시 보관 파일을 지울 수 없습니다. ") + Path;
                return false;
            }
            return true;
        }
        if (Index == INDEX_NONE)
        {
            return true;
        }
    }
    else if (Index == INDEX_NONE)
    {
        Drafts.Drafts.Add(Draft);
    }
    else
    {
        FJJReviewDraft& Existing = Drafts.Drafts[Index];
        if (Existing.Text.Equals(Draft.Text, ESearchCase::CaseSensitive)
            && Existing.BaseText.Equals(Draft.BaseText, ESearchCase::CaseSensitive)
            && Existing.StartFrame == Draft.StartFrame && Existing.EndFrame == Draft.EndFrame)
        {
            return true;
        }
        Existing = Draft;
    }

    if (!JJAnimReviewModel::ValidateDrafts(Drafts, CanonicalAsset, Error))
    {
        return false;
    }
    const FString Staged = Path + TEXT(".next");
    FString Json;
    // A65: only the annotation tab writes drafts, independently of bundle transactions.
    if (!IFileManager::Get().MakeDirectory(*AssetDirectory, true)
        || !JJAnimReviewModel::ToJson(Drafts, Json) || !SaveText(Staged, Json)
        || !MoveFileExW(*Staged, *Path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        Error = TEXT("임시 보관 파일을 저장할 수 없습니다. ") + Path;
        return false;
    }
    return true;
}

bool FJJAnimReviewStore::SaveMontage(const FString& Markdown, FString& Error) const
{
    using namespace JJAnimReviewStorePrivate;
    if (!WriteLock)
    {
        Error = TEXT("Montage review requires the asset write lock");
        return false;
    }

    const FString Path = AssetDirectory / TEXT("montage.md");
    const FString Staged = Path + TEXT(".next");
    // A56: reuse the brief.json same-directory replacement policy.
    if (!SaveText(Staged, Markdown)
        || !MoveFileExW(*Staged, *Path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        Error = TEXT("Cannot save montage.md: ") + Path;
        return false;
    }
    return true;
}

bool FJJAnimReviewStore::ReadClip(FJJReviewClipInfo& Clip, FString& Error) const
{
    const FString Path = AssetDirectory / TEXT("clip.json");
    Clip = FJJReviewClipInfo();
    Clip.Asset = CanonicalAsset;
    if (!IFileManager::Get().FileExists(*Path) && !IFileManager::Get().DirectoryExists(*Path))
    {
        return true;
    }
    FString Json;
    if (!FFileHelper::LoadFileToString(Json, *Path)
        || !JJAnimReviewModel::FromJson(Json, Clip, Error)
        || !JJAnimReviewModel::ValidateClip(Clip, CanonicalAsset, Error))
    {
        Error = TEXT("Cannot read clip.json: ") + Path + TEXT(" ") + Error;
        return false;
    }
    return true;
}

bool FJJAnimReviewStore::SaveClip(const FJJReviewClipInfo& Clip, FString& Error) const
{
    using namespace JJAnimReviewStorePrivate;
    if (!WriteLock || !JJAnimReviewModel::ValidateClip(Clip, CanonicalAsset, Error))
    {
        return false;
    }
    FJJReviewClipInfo Existing;
    if (!ReadClip(Existing, Error))
    {
        return false;
    }
    const FString Path = AssetDirectory / TEXT("clip.json");
    const FString Staged = Path + TEXT(".next");
    FString Json;
    // A36: Win64 same-directory replacement avoids the file manager's delete-before-move window.
    if (!JJAnimReviewModel::ToJson(Clip, Json) || !SaveText(Staged, Json)
        || !MoveFileExW(*Staged, *Path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        Error = TEXT("Cannot save clip.json: ") + Path;
        return false;
    }
    return true;
}

bool FJJAnimReviewStore::ReadTargets(FJJReviewTargets& Targets, FString& Error, const FString& Take) const
{
    const FString Directory = Take.IsEmpty() ? AssetDirectory : GetTakeDirectory(Take);
    if (!Take.IsEmpty() && !IsOwnedTake(Directory))
    {
        Error = TEXT("Invalid take directory");
        return false;
    }
    const FString Path = Directory / TEXT("targets.json");
    Targets = FJJReviewTargets();
    Targets.Asset = CanonicalAsset;
    if (!IFileManager::Get().FileExists(*Path) && !IFileManager::Get().DirectoryExists(*Path))
    {
        return true;
    }
    FString Json;
    if (!FFileHelper::LoadFileToString(Json, *Path)
        || !JJAnimReviewModel::FromJson(Json, Targets, Error)
        || !JJAnimReviewTargets::ValidateTargets(Targets, CanonicalAsset, Error))
    {
        Error = TEXT("Cannot read targets.json: ") + Path + TEXT(" ") + Error;
        return false;
    }
    return true;
}

bool FJJAnimReviewStore::SaveTargets(const FJJReviewTargets& Targets, FString& Error, const FString& Take) const
{
    using namespace JJAnimReviewStorePrivate;
    if (!WriteLock || !JJAnimReviewTargets::ValidateTargets(Targets, CanonicalAsset, Error))
    {
        return false;
    }
    const FString Directory = Take.IsEmpty() ? AssetDirectory : GetTakeDirectory(Take);
    if (!Take.IsEmpty() && !IsOwnedTake(Directory))
    {
        Error = TEXT("Invalid take directory");
        return false;
    }
    const FString Path = Directory / TEXT("targets.json");
    if (Take.IsEmpty())
    {
        FJJReviewTargets Existing;
        if (!ReadTargets(Existing, Error))
        {
            return false;
        }
    }
    else if (Targets.Boxes.IsEmpty() && Targets.Partners.IsEmpty())
    {
        if (IFileManager::Get().DirectoryExists(*Path)
            || (IFileManager::Get().FileExists(*Path) && !IFileManager::Get().Delete(*Path, false, false, true)))
        {
            Error = TEXT("Cannot remove old target snapshot: ") + Path;
            return false;
        }
        return true;
    }
    const FString Staged = Path + TEXT(".next");
    FString Json;
    if (!JJAnimReviewModel::ToJson(Targets, Json) || !SaveText(Staged, Json)
        || !MoveFileExW(*Staged, *Path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        Error = TEXT("Cannot save targets.json: ") + Path;
        return false;
    }
    return true;
}

void FJJAnimReviewStore::ReadAnnotationFrames(const FJJReviewBundle& Bundle, TMap<FString, int32>& LastFrames,
    const FJJReviewPoseData* CurrentPose) const
{
    LastFrames.Reset();
    TSet<FString> Required;
    Required.Add(Bundle.Take);
    for (const auto& Note : Bundle.Annotations)
    {
        if ((Note.Status == TEXT("open") || Note.Author == TEXT("ai")) && Note.AuthoredTake != Bundle.Take)
        {
            Required.Add(Note.AuthoredTake);
        }
    }
    if (CurrentPose)
    {
        const auto Last = JJAnimReviewModel::LastFrame(CurrentPose->DurationSeconds, CurrentPose->RateNumerator, CurrentPose->RateDenominator);
        if (Last.IsSet())
        {
            LastFrames.Add(Bundle.Take, Last.GetValue());
        }
        Required.Remove(Bundle.Take);
    }
    for (const FString& Take : Required)
    {
        int32 TakeNumber = 0;
        if (!JJAnimReviewModel::ParseTakeName(Take, TakeNumber))
        {
            continue;
        }
        const FString Directory = GetTakeDirectory(Take);
        if (!IsOwnedTake(Directory) || IFileManager::Get().FileExists(*(Directory / TEXT(".transaction"))))
        {
            continue;
        }
        TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*(Directory / TEXT("pose.json"))));
        if (!Reader || Reader->TotalSize() <= 0)
        {
            continue;
        }
        uint8 Bytes[4096];
        const int32 Size = int32(FMath::Min<int64>(Reader->TotalSize(), sizeof(Bytes)));
        Reader->Serialize(Bytes, Size);
        if (Reader->IsError())
        {
            continue;
        }
        const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Bytes), Size);
        const FString Prefix(Converted.Length(), Converted.Get());
        const auto Last = JJAnimReviewModel::LastFrameFromPosePrefix(Prefix);
        if (Last.IsSet())
        {
            LastFrames.Add(Take, Last.GetValue());
        }
    }
}

bool FJJAnimReviewStore::ReadPose(const FJJReviewBundle& Bundle, FJJReviewPoseData& Pose, FString& Error) const
{
    FString Json;
    FString ActualId;
    const FString Directory = GetTakeDirectory(Bundle.Take);
    if (Bundle.ContentId.StartsWith(TEXT("pose_md5_v1:")))
    {
        Error = TEXT("Legacy v1 pose verification is unavailable in the v2 reader. Run the review again to create a v2 take; preserve the v1 folder: ")
            + Directory;
        return false;
    }
    if (!IsOwnedTake(Directory) || !FFileHelper::LoadFileToString(Json, *(Directory / TEXT("pose.json")))
        || !JJAnimReviewModel::FromJson(Json, Pose, Error)
        || !JJAnimReviewModel::ComputeContentId(Pose, ActualId, Error)
        || Pose.ContentId != Bundle.ContentId || ActualId != Bundle.ContentId)
    {
        Error = TEXT("Pose/review identity mismatch or unreadable pose: ") + Directory + TEXT(" ") + Error
            + JJAnimReviewStorePrivate::RecoveryHint(Directory);
        return false;
    }
    return true;
}

bool FJJAnimReviewStore::Save(const FJJReviewBundle& Bundle, const FJJReviewPoseData& Pose, FString& Error, const FString& TargetLine)
{
    using namespace JJAnimReviewStorePrivate;
    const FString Directory = GetTakeDirectory(Bundle.Take);
    FString Computed;
    if (!WriteLock || !Bundle.Asset.Equals(CanonicalAsset, ESearchCase::IgnoreCase)
        || Pose.SchemaVersion != 2 || !IsOwnedTake(Directory) || !JJAnimReviewModel::ValidateBundle(Bundle, Error)
        || !JJAnimReviewModel::ComputeContentId(Pose, Computed, Error)
        || Computed != Bundle.ContentId || Pose.ContentId != Bundle.ContentId)
    {
        Error = TEXT("Refusing to save an invalid bundle: ") + Error;
        return false;
    }
    // Refuse collisions before recovery or staging can rewrite committed data.
    TArray<FJJReviewBundle> ExistingTakes;
    if (!ReadTakes(ExistingTakes, Error))
    {
        return false;
    }
    if (!IFileManager::Get().MakeDirectory(*Directory, true) || !Recover(Directory, Error))
    {
        Error = TEXT("Cannot prepare take directory: ") + Directory + TEXT(" ") + Error;
        return false;
    }
    FString PoseJson;
    FString ReviewJson;
    if (!JJAnimReviewModel::ToJson(Pose, PoseJson) || !JJAnimReviewModel::ToJson(Bundle, ReviewJson))
    {
        Error = TEXT("Bundle serialization failed");
        return false;
    }
    FJJReviewSummaryContext Context;
    FString BriefError;
    Context.bBriefReadFailed = !ReadBrief(Context.Brief, BriefError);
    ReadAnnotationFrames(Bundle, Context.LastFrames, &Pose);
    const FString Texts[] =
    {
        PoseJson, JJAnimReviewModel::MakeMarkdown(Bundle, TargetLine, Context), ReviewJson
    };
    const bool bExisting = IFileManager::Get().FileExists(*(Directory / TEXT("review.json")));
    if (!bExisting && !SaveText(Directory / TEXT(".uncommitted"), TEXT("new")))
    {
        Error = TEXT("Cannot mark new staging directory");
        return false;
    }
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(CoreFiles); ++Index)
    {
        const FString Path = Directory / CoreFiles[Index];
        if (!SaveText(Path + TEXT(".next"), Texts[Index])
            || (bExisting && !Copy(Path + TEXT(".previous"), Path)))
        {
            Error = TEXT("Cannot stage bundle; committed files preserved: ") + Path;
            return false;
        }
    }
    const FString Marker = Directory / TEXT(".transaction");
    if (!SaveText(Marker, bExisting ? TEXT("existing") : TEXT("new")))
    {
        Error = TEXT("Cannot create transaction marker");
        return false;
    }
    for (const TCHAR* File : CoreFiles)
    {
        const FString Path = Directory / File;
        if (!Copy(Path, Path + TEXT(".next")))
        {
            FString RecoveryError;
            const bool bRecovered = Recover(Directory, RecoveryError);
            Error = TEXT("Bundle write failed: ") + Path;
            if (!bRecovered)
            {
                Error += TEXT("; recovery required: ") + RecoveryError;
            }
            return false;
        }
    }
    // review.json is written last; marker removal commits all three files.
    if (!IFileManager::Get().Delete(*Marker, true, false, true))
    {
        Error = TEXT("Bundle transaction not committed; will restore previous state next time");
        return false;
    }
    for (const TCHAR* File : CoreFiles)
    {
        const FString Path = Directory / File;
        IFileManager::Get().Delete(*(Path + TEXT(".next")), false, false, true);
        IFileManager::Get().Delete(*(Path + TEXT(".previous")), false, false, true);
    }
    IFileManager::Get().Delete(*(Directory / TEXT(".uncommitted")), false, false, true);
    return true;
}

void FJJAnimReviewStore::Prune(const TArray<FJJReviewBundle>& Takes, TArray<FString>& Warnings)
{
    if (bReadOnly || !WriteLock)
    {
        Warnings.Add(TEXT("Retention cleanup skipped: writer lock required."));
        return;
    }
    for (int32 Index : JJAnimReviewModel::SelectPrunableTakes(Takes))
    {
        const FString Directory = GetTakeDirectory(Takes[Index].Take);
        if (!IsOwnedTake(Directory) || !IFileManager::Get().DeleteDirectory(*Directory, false, true))
        {
            Warnings.Add(TEXT("Retention cleanup skipped/failed: ") + Directory);
        }
    }
    // Re-read after deletion: a failed take deletion must keep its image references.
    TArray<FJJReviewBundle> Remaining;
    FString Error;
    if (!ReadTakes(Remaining, Error))
    {
        Warnings.Add(TEXT("Image cleanup skipped: ") + Error);
        return;
    }
    TArray<FString> Folders;
    IFileManager::Get().FindFiles(Folders, *(AssetDirectory / TEXT("notes/*")), false, true);
    for (const FString& Folder : JJAnimReviewNotes::UnreferencedImageFolders(Folders, Remaining))
    {
        const FString Directory = AssetDirectory / TEXT("notes") / Folder;
        if (!IFileManager::Get().DeleteDirectory(*Directory, false, true))
        {
            Warnings.Add(TEXT("Image cleanup failed: ") + Directory);
        }
    }
}

FString FJJAnimReviewStore::GetImagePath(const FString& Relative) const
{
    return JJAnimReviewNotes::IsSafeImagePath(Relative) ? AssetDirectory / Relative : FString();
}

bool FJJAnimReviewStore::ImportImage(FJJReviewAnnotation& Annotation, const FString& Source, FString& Error)
{
    FJJReviewNewImage Image;
    Image.SourcePath = Source;
    return ImportImage(Annotation, Image, Error);
}

bool FJJAnimReviewStore::ImportImage(FJJReviewAnnotation& Annotation, const FJJReviewNewImage& Source, FString& Error)
{
    FString Extension = Source.Png.IsEmpty() ? FPaths::GetExtension(Source.SourcePath).ToLower() : TEXT("png");
    if (Extension == TEXT("jpeg"))
    {
        Extension = TEXT("jpg");
    }
    const FString Relative = TEXT("notes/") + Annotation.AnnotationId + TEXT("/")
        + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".") + Extension;
    const FString Destination = GetImagePath(Relative);
    if (bReadOnly || !WriteLock || Destination.IsEmpty() || (Extension != TEXT("png") && Extension != TEXT("jpg"))
        || !IFileManager::Get().MakeDirectory(*FPaths::GetPath(Destination), true))
    {
        Error = TEXT("Cannot copy PNG/JPG annotation attachment.");
        return false;
    }
    const bool bSaved = Source.Png.IsEmpty()
        ? IFileManager::Get().Copy(*Destination, *Source.SourcePath, false, false, false) == COPY_OK
        : FFileHelper::SaveArrayToFile(Source.Png, *Destination);
    if (!bSaved)
    {
        IFileManager::Get().Delete(*Destination, false, false, true);
        Error = TEXT("Cannot copy PNG/JPG annotation attachment.");
        return false;
    }
    Annotation.Images.Add(Relative);
    return true;
}

void FJJAnimReviewStore::RemoveImportedImages(const TArray<FString>& Images) const
{
    if (!WriteLock || bReadOnly)
    {
        return;
    }
    for (const FString& Image : Images)
    {
        const FString Path = GetImagePath(Image);
        if (!Path.IsEmpty())
        {
            IFileManager::Get().Delete(*Path, false, false, true);
        }
    }
}
