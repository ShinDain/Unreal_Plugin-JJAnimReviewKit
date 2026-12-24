#include "JJAnimReviewService.h"
#include "JJAnimReviewNotes.h"

#include "JJAnimReviewEngineCompat.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewStore.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "JJAnimReviewEditing.h"
#include "JJAnimReviewComparison.h"
#include "JJAnimReviewFindings.h"
#include "JJAnimReviewMontage.h"
#include "JJAnimReviewTargets.h"
#include "JJAnimReviewWeapons.h"

namespace JJAnimReviewServicePrivate
{
    FString SummaryLine(const FString& TargetLine, const FString& Asset, UAnimSequence* Animation = nullptr)
    {
        TArray<FJJReviewWeapon> Weapons;
        FString Error;
        if (!JJAnimReviewEngineCompat::LoadWeaponSettings(Weapons, Error))
        {
            return JJAnimReviewWeapons::SummaryLine(TargetLine, Weapons, true);
        }
        if (!Weapons.ContainsByPredicate([&Asset](const FJJReviewWeapon& Weapon)
            {
                return JJAnimReviewWeapons::Matches(Asset, Weapon.Clips);
            }))
        {
            return TargetLine;
        }
        if (!Animation)
        {
            Animation = JJAnimReviewEngineCompat::LoadAnimation(Asset, Error);
            if (!Animation)
            {
                return JJAnimReviewWeapons::SummaryLine(TargetLine, Weapons, true);
            }
        }
        JJAnimReviewEngineCompat::FilterWeaponSettings(Animation, Asset, Weapons);
        return JJAnimReviewWeapons::SummaryLine(TargetLine, Weapons);
    }

    bool QuestionBefore(const FJJReviewQuestion& A, const FJJReviewQuestion& B)
    {
        const int32 AssetOrder = A.Asset.Compare(B.Asset, ESearchCase::IgnoreCase);
        if (AssetOrder != 0)
        {
            return AssetOrder < 0;
        }
        const int32 StartA = JJAnimReviewNotes::Range(A.Annotation).X;
        const int32 StartB = JJAnimReviewNotes::Range(B.Annotation).X;
        if (StartA != StartB)
        {
            return StartA < StartB;
        }
        return A.Annotation.AnnotationId.Compare(B.Annotation.AnnotationId, ESearchCase::CaseSensitive) < 0;
    }

    bool HasCommaSeparatedSkip(const FString& Reason)
    {
        static const FJJReviewProfileSettings Defaults;
        for (int32 Comma = 0; Comma + 1 < Reason.Len(); ++Comma)
        {
            if (Reason[Comma] != TEXT(','))
            {
                continue;
            }
            const int32 Colon = Reason.Find(TEXT(":"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Comma + 1);
            if (Colon == INDEX_NONE)
            {
                break;
            }
            const FString Candidate = Reason.Mid(Comma + 1, Colon - Comma - 1).TrimStartAndEnd();
            if (Defaults.Checks.Contains(FName(*Candidate)) || JJAnimReviewTargets::IsTargetCheck(Candidate)
                || JJAnimReviewWeapons::IsCheck(Candidate))
            {
                return true;
            }
        }
        return false;
    }

    bool UpdateClip(const FJJAnimReviewRequest& Request, UAnimSequence* Animation,
        FJJReviewClipInfo& Clip, FString& Error)
    {
        if (Request.Sources.IsSet())
        {
            Clip.Sources.Reset();
            if (Request.Sources.GetValue() != TEXT("none"))
            {
                TArray<FString> Paths;
                Request.Sources.GetValue().ParseIntoArray(Paths, TEXT(","), false);
                if (Paths.IsEmpty())
                {
                    Error = TEXT("Sources requires one or more asset paths, or none");
                    return false;
                }
                for (const FString& Path : Paths)
                {
                    FString Canonical;
                    if (!JJAnimReviewEngineCompat::NormalizeAssetPath(Path, Canonical, Error))
                    {
                        return false;
                    }
                    UAnimSequence* Source = JJAnimReviewEngineCompat::LoadAnimation(Canonical, Error);
                    if (!Source || Source == Animation)
                    {
                        if (Source == Animation)
                        {
                            Error = TEXT("An animation cannot be its own source: ") + Canonical;
                        }
                        return false;
                    }
                    Clip.Sources.AddUnique(Canonical);
                }
            }
        }
        if (Request.Loop.IsSet())
        {
            Clip.Loop = Request.Loop.GetValue();
        }
        if (Request.JointStandard.IsSet())
        {
            Clip.JointStandard = Request.JointStandard.GetValue();
        }
        if (Request.Skip.IsSet())
        {
            Clip.SkipChecks.Reset();
            if (Request.Skip.GetValue() != TEXT("none"))
            {
                TArray<FString> Entries;
                Request.Skip.GetValue().ParseIntoArray(Entries, TEXT(";"), false);
                if (Entries.IsEmpty())
                {
                    Error = TEXT("Skip requires check:reason entries, or none");
                    return false;
                }
                for (const FString& Entry : Entries)
                {
                    FJJReviewSkippedCheck Skip;
                    if (!Entry.Split(TEXT(":"), &Skip.Check, &Skip.Reason))
                    {
                        Error = TEXT("Skip requires check:reason: ") + Entry;
                        return false;
                    }
                    if (HasCommaSeparatedSkip(Skip.Reason))
                    {
                        Error = TEXT("-Skip 항목은 ';'로 구분하세요: ") + Entry;
                        return false;
                    }
                    Skip.Check.TrimStartAndEndInline();
                    Skip.Reason.TrimStartAndEndInline();
                    Clip.SkipChecks.Add(MoveTemp(Skip));
                }
            }
        }
        return JJAnimReviewModel::ValidateClip(Clip, Clip.Asset, Error);
    }

    bool SameTopology(const FJJReviewPoseData& A, const FJJReviewPoseData& B)
    {
        return A.BoneNames == B.BoneNames && A.ParentIndices == B.ParentIndices;
    }

    TArray<FJJReviewFinding> SourceFindings(UAnimSequence* Animation, const FJJReviewPoseData& Pose,
        FJJReviewBundle& Bundle, const FJJReviewCheckContext& CurrentContext)
    {
        TArray<FJJReviewFinding> Findings;
        for (const FString& Path : Bundle.Clip.Sources)
        {
            FString Error;
            FString Canonical;
            UAnimSequence* Source = nullptr;
            if (JJAnimReviewEngineCompat::NormalizeAssetPath(Path, Canonical, Error))
            {
                Source = JJAnimReviewEngineCompat::LoadAnimation(Canonical, Error);
            }
            TArray<double> Times;
            FJJReviewPoseData SourcePose;
            FString ContentId;
            if (!Source || Source == Animation
                || !JJAnimReviewEngineCompat::GetSourceTimes(Source, Times, Error)
                || !JJAnimReviewEngineCompat::Sample(Source, Times, SourcePose, Error)
                || !JJAnimReviewModel::ComputeContentId(SourcePose, ContentId, Error)
                || !SameTopology(Pose, SourcePose))
            {
                if (Error.IsEmpty())
                {
                    Error = TEXT("Same asset or bone names/order/hierarchy mismatch");
                }
                Bundle.Warnings.Add(TEXT("Source comparison skipped: ") + Path + TEXT(" | ") + Error);
                continue;
            }
            if (static_cast<int64>(Pose.RateNumerator) * SourcePose.RateDenominator
                != static_cast<int64>(SourcePose.RateNumerator) * Pose.RateDenominator)
            {
                Bundle.Warnings.Add(TEXT("Source sampling rate differs; pop depends on frame interval: ") + Path);
            }
            FJJReviewCheckContext Context = CurrentContext;
            Context.bLooping = JJAnimReviewEngineCompat::IsLooping(Source) && CurrentContext.bLooping;
            Findings.Append(JJAnimReviewFindings::Group(JJAnimReviewChecks::Evaluate(SourcePose, Bundle.ProfileSettings, Context)));
        }
        return Findings;
    }
}

bool JJAnimReviewService::ReadDrafts(const FString& Asset, FJJReviewDrafts& Out, FString& Error)
{
    if (!IsInGameThread())
    {
        Error = TEXT("Game thread required");
        return false;
    }
    FString Canonical;
    FJJAnimReviewStore Store;
    return JJAnimReviewEngineCompat::NormalizeAssetPath(Asset, Canonical, Error)
        && Store.OpenReadOnly(FString(), Canonical, Error) && Store.ReadDrafts(Out, Error);
}

bool JJAnimReviewService::SaveDraft(const FString& Asset, const FJJReviewDraft& Draft, FString& Error)
{
    if (!IsInGameThread())
    {
        Error = TEXT("Game thread required");
        return false;
    }
    FString Canonical;
    FJJAnimReviewStore Store;
    return JJAnimReviewEngineCompat::NormalizeAssetPath(Asset, Canonical, Error)
        && Store.OpenReadOnly(FString(), Canonical, Error) && Store.SaveDraft(Draft, Error);
}

bool JJAnimReviewService::ReadBrief(const FString& Asset, FJJReviewBrief& Brief, FString& Error)
{
    if (!IsInGameThread())
    {
        Error = TEXT("Game thread required");
        return false;
    }
    FString Canonical;
    FString Root;
    FJJAnimReviewStore Store;
    return JJAnimReviewEngineCompat::NormalizeAssetPath(Asset, Canonical, Error)
        && FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error)
        && Store.OpenReadOnly(Root, Canonical, Error) && Store.ReadBrief(Brief, Error);
}

bool JJAnimReviewService::SaveBrief(const FString& Asset, const FJJReviewBrief& Expected, const FJJReviewBrief& Brief,
    const TArray<FJJReviewNewImage>& NewImages, FString& Error)
{
    if (!IsInGameThread())
    {
        Error = TEXT("Game thread required");
        return false;
    }
    FString Canonical;
    FString Root;
    FJJAnimReviewStore Store;
    FJJReviewBrief Existing;
    if (!JJAnimReviewEngineCompat::NormalizeAssetPath(Asset, Canonical, Error)
        || !JJAnimReviewModel::ValidateBrief(Brief, Canonical, Error)
        || !FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error)
        || !Store.Open(Root, Canonical, Error) || !Store.ReadBrief(Existing, Error))
    {
        return false;
    }
    if (!JJAnimReviewModel::EqualBrief(Existing, Expected))
    {
        Error = TEXT("클립 방향 파일이 변경되었습니다. 새로고침하세요.");
        return false;
    }
    FJJReviewAnnotation Attachments;
    Attachments.AnnotationId = TEXT("brief");
    TArray<FString> Imported;
    for (const auto& Image : NewImages)
    {
        if (!Store.ImportImage(Attachments, Image, Error))
        {
            Store.RemoveImportedImages(Imported);
            return false;
        }
        Imported.Add(Attachments.Images.Last());
    }
    FJJReviewBrief Next = Brief;
    Next.Images.Append(Imported);
    if (!Store.SaveBrief(Next, Error))
    {
        Store.RemoveImportedImages(Imported);
        return false;
    }
    TArray<FJJReviewBundle> Takes;
    FString SummaryError;
    bool bSummarySaved = Store.ReadTakes(Takes, SummaryError);
    if (bSummarySaved && !Takes.IsEmpty())
    {
        const auto& Latest = Takes.Last();
        FJJReviewPoseData Pose;
        FJJReviewTargets Snapshot;
        FString SnapshotError;
        const FString TargetLine = Store.ReadTargets(Snapshot, SnapshotError, Latest.Take)
            ? JJAnimReviewTargets::TargetLine(Snapshot) : TEXT("대상: 사본을 읽을 수 없음");
        const FString SummaryLine = JJAnimReviewServicePrivate::SummaryLine(TargetLine, Canonical);
        bSummarySaved = Store.ReadPose(Latest, Pose, SummaryError) && Store.Save(Latest, Pose, SummaryError, SummaryLine);
    }
    if (!bSummarySaved)
    {
        if (!Error.IsEmpty())
        {
            Error += TEXT("\n");
        }
        Error += TEXT("요약은 다음 리뷰 때 갱신됩니다.");
    }
    return true;
}

bool JJAnimReviewService::ReadTargets(const FString& Asset, FJJReviewTargets& Targets, FString& Error)
{
    if (!IsInGameThread())
    {
        Error = TEXT("Game thread required");
        return false;
    }
    FString Canonical;
    FString Root;
    FJJAnimReviewStore Store;
    return JJAnimReviewEngineCompat::NormalizeAssetPath(Asset, Canonical, Error)
        && FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error)
        && Store.OpenReadOnly(Root, Canonical, Error) && Store.ReadTargets(Targets, Error);
}

bool JJAnimReviewService::SaveTargets(const FString& Asset, const FJJReviewTargets& Expected,
    const FJJReviewTargets& Targets, FString& Error)
{
    FString Canonical;
    FString Root;
    FJJAnimReviewStore Store;
    FJJReviewTargets Existing;
    if (!IsInGameThread())
    {
        Error = TEXT("Game thread required");
        return false;
    }
    if (!JJAnimReviewEngineCompat::NormalizeAssetPath(Asset, Canonical, Error)
        || !FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error)
        || !Store.Open(Root, Canonical, Error) || !Store.ReadTargets(Existing, Error))
    {
        return false;
    }
    if (!JJAnimReviewTargets::Equal(Expected, Existing))
    {
        Error = TEXT("대상 파일이 변경되었습니다. 새로고침하세요.");
        return false;
    }
    return Store.SaveTargets(Targets, Error);
}

bool JJAnimReviewService::ReadQuestions(TArray<FJJReviewQuestion>& Out, int32& Unreadable, FString& Error)
{
    Out.Reset();
    Unreadable = 0;
    if (!IsInGameThread())
    {
        Error = TEXT("Game thread required");
        return false;
    }

    TArray<FJJReviewBundle> Bundles;
    if (!FJJAnimReviewStore::ScanLatest(FString(), Bundles, Unreadable, Error))
    {
        return false;
    }
    for (const FJJReviewBundle& Bundle : Bundles)
    {
        if (JJAnimReviewEngineCompat::AnimationPackageExists(Bundle.Asset))
        {
            AppendQuestions(Bundle, Out);
        }
    }
    SortQuestions(Out);
    return true;
}

void JJAnimReviewService::AppendQuestions(const FJJReviewBundle& Bundle, TArray<FJJReviewQuestion>& Out)
{
    for (const FJJReviewAnnotation& Item : Bundle.Annotations)
    {
        if (JJAnimReviewNotes::Turn(Item) == EJJReviewTurn::User)
        {
            FJJReviewQuestion& Question = Out.AddDefaulted_GetRef();
            Question.Asset = Bundle.Asset;
            Question.Take = Bundle.Take;
            Question.ContentId = Bundle.ContentId;
            Question.Annotation = Item;
        }
    }
}

void JJAnimReviewService::SortQuestions(TArray<FJJReviewQuestion>& Questions)
{
    Questions.Sort(JJAnimReviewServicePrivate::QuestionBefore);
}

int32 JJAnimReviewService::NextQuestion(const TArray<FJJReviewQuestion>& Questions, const FString& Asset,
    const FString& SelectedId, const FJJReviewQuestion* LastPosition)
{
    if (Questions.IsEmpty())
    {
        return INDEX_NONE;
    }
    const int32 SelectedIndex = Questions.IndexOfByPredicate([&](const FJJReviewQuestion& Question)
    {
        return Question.Asset.Equals(Asset, ESearchCase::IgnoreCase)
            && Question.Annotation.AnnotationId == SelectedId;
    });
    if (SelectedIndex != INDEX_NONE)
    {
        return (SelectedIndex + 1) % Questions.Num();
    }
    if (LastPosition && LastPosition->Asset.Equals(Asset, ESearchCase::IgnoreCase))
    {
        const int32 FollowingIndex = Questions.IndexOfByPredicate([LastPosition](const FJJReviewQuestion& Question)
        {
            return JJAnimReviewServicePrivate::QuestionBefore(*LastPosition, Question);
        });
        return FollowingIndex == INDEX_NONE ? 0 : FollowingIndex;
    }

    const int32 FirstInAsset = Questions.IndexOfByPredicate([&Asset](const FJJReviewQuestion& Question)
    {
        return Question.Asset.Equals(Asset, ESearchCase::IgnoreCase);
    });
    return FirstInAsset == INDEX_NONE ? 0 : FirstInAsset;
}

bool JJAnimReviewService::ReadLatest(const FString& Asset, FJJReviewBundle& Bundle,
    TArray<FJJReviewBundle>& Takes, FString& Error)
{
    if (!IsInGameThread())
    {
        Error = TEXT("Game thread required");
        return false;
    }
    FString Canonical;
    FString Root;
    FJJAnimReviewStore Store;
    if (!JJAnimReviewEngineCompat::NormalizeAssetPath(Asset, Canonical, Error)
        || !FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error)
        || !Store.OpenReadOnly(Root, Canonical, Error) || !Store.ReadTakes(Takes, Error))
    {
        return false;
    }
    if (Takes.IsEmpty())
    {
        Error = TEXT("Create a review bundle first (default output folder).");
        return false;
    }
    Bundle = Takes.Last();
    return true;
}

bool JJAnimReviewService::ReadTakePose(const FString& Asset, const FString& Take,
    FJJReviewPoseData& Pose, FString& Error)
{
    FJJReviewBundle Latest;
    TArray<FJJReviewBundle> Takes;
    if (!ReadLatest(Asset, Latest, Takes, Error))
    {
        return false;
    }

    const FJJReviewBundle* Found = Takes.FindByPredicate([&Take](const FJJReviewBundle& Candidate)
    {
        return Candidate.Take == Take;
    });
    if (!Found)
    {
        Error = TEXT("Take not found: ") + Take;
        return false;
    }

    FString Canonical;
    FString Root;
    FJJAnimReviewStore Store;
    if (!JJAnimReviewEngineCompat::NormalizeAssetPath(Asset, Canonical, Error)
        || !FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error)
        || !Store.OpenReadOnly(Root, Canonical, Error))
    {
        return false;
    }

    return Store.ReadPose(*Found, Pose, Error);
}

bool JJAnimReviewService::EditAnnotation(const FString& Asset, const FString& ExpectedContentId,
    FJJReviewAnnotation Annotation, const FString& Operation, FString& Error, FString* SavedId)
{
    return EditAnnotationWithImages(Asset, ExpectedContentId, MoveTemp(Annotation), Operation, {}, Error, SavedId);
}

bool JJAnimReviewService::EditAnnotationWithImage(const FString& Asset, const FString& ExpectedContentId,
    FJJReviewAnnotation Annotation, const FString& Operation, const FString& SourceImage, FString& Error)
{
    TArray<FJJReviewNewImage> Images;
    if (!SourceImage.IsEmpty())
    {
        Images.AddDefaulted_GetRef().SourcePath = SourceImage;
    }
    return EditAnnotationWithImages(Asset, ExpectedContentId, MoveTemp(Annotation), Operation, Images, Error);
}

bool JJAnimReviewService::EditAnnotationWithImages(const FString& Asset, const FString& ExpectedContentId,
    FJJReviewAnnotation Annotation, const FString& Operation, const TArray<FJJReviewNewImage>& Images,
    FString& Error, FString* SavedId, const FJJReviewAnnotation* Expected)
{
    if (!IsInGameThread())
    {
        Error = TEXT("Game thread required");
        return false;
    }
    FString Canonical;
    FString Root;
    FJJAnimReviewStore Store;
    TArray<FJJReviewBundle> Takes;
    if (!JJAnimReviewEngineCompat::NormalizeAssetPath(Asset, Canonical, Error)
        || !FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error)
        || !Store.Open(Root, Canonical, Error) || !Store.ReadTakes(Takes, Error))
    {
        return false;
    }
    if (Takes.IsEmpty() || Takes.Last().ContentId != ExpectedContentId)
    {
        Error = TEXT("Review changed; refresh the annotation tab.");
        return false;
    }
    FJJReviewBundle Bundle = Takes.Last();
    FJJReviewPoseData Pose;
    if (!Store.ReadPose(Bundle, Pose, Error))
    {
        return false;
    }
    // A2 sampler revalidates unsaved edits before attaching notes to a content version.
    UAnimSequence* Animation = JJAnimReviewEngineCompat::LoadAnimation(Canonical, Error);
    TArray<double> Times;
    FJJReviewPoseData Current;
    FString Content;
    if (!Animation || !JJAnimReviewEngineCompat::GetSourceTimes(Animation, Times, Error)
        || !JJAnimReviewEngineCompat::Sample(Animation, Times, Current, Error)
        || !JJAnimReviewModel::ComputeContentId(Current, Content, Error))
    {
        return false;
    }
    if (Content != ExpectedContentId)
    {
        Error = TEXT("Animation content changed. Create a review bundle, then refresh the tab.");
        return false;
    }
    const bool bReply = Operation == TEXT("reply");
    const bool bWriteContent = Operation == TEXT("add") || Operation == TEXT("update");
    if (Expected)
    {
        const FJJReviewAnnotation* Existing = Bundle.Annotations.FindByPredicate([&](const FJJReviewAnnotation& Note)
        {
            return Note.AnnotationId == Annotation.AnnotationId;
        });
        if (!Existing || !JJAnimReviewEditing::SameEditTarget(*Existing, *Expected))
        {
            Error = TEXT("그 사이 원래 주석이 바뀌었습니다. 탭을 새로고침한 뒤 다시 저장하세요.");
            return false;
        }
    }
    if (bWriteContent || (bReply && Annotation.Frame != INDEX_NONE))
    {
        const int32 End = Annotation.EndFrame == INDEX_NONE ? Annotation.Frame : Annotation.EndFrame;
        if (Pose.Samples.IsEmpty() || Annotation.Frame < 0 || End < Annotation.Frame
            || End > Pose.Samples.Last().SourceFrame)
        {
            Error = TEXT("Invalid annotation range: require 0 <= start <= end <= last sample frame.");
            return false;
        }
    }
    if (bWriteContent && !Annotation.Bone.IsNone() && !Pose.BoneNames.Contains(Annotation.Bone))
    {
        Error = TEXT("Annotation references a missing bone.");
        return false;
    }
    for (FName Bone : Annotation.Bones)
    {
        if (bWriteContent && !Pose.BoneNames.Contains(Bone))
        {
            Error = TEXT("Annotation target references a missing bone.");
            return false;
        }
    }
    const int32 EditedIndex = Bundle.Annotations.IndexOfByPredicate([&](const FJJReviewAnnotation& Note)
    {
        return Note.AnnotationId == Annotation.AnnotationId;
    });

    if (Operation == TEXT("add"))
    {
        Annotation.AnnotationId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    }

    TArray<FString> Imported;
    if (!Images.IsEmpty())
    {
        if ((!bWriteContent && !bReply) || (Operation != TEXT("add") && EditedIndex == INDEX_NONE))
        {
            Error = TEXT("Invalid annotation image operation.");
            return false;
        }
        for (const FJJReviewNewImage& Image : Images)
        {
            if (!Store.ImportImage(Annotation, Image, Error))
            {
                Store.RemoveImportedImages(Imported);
                return false;
            }
            Imported.Add(Annotation.Images.Last());
        }
    }

    if (!JJAnimReviewEditing::Apply(Bundle, MoveTemp(Annotation), Operation, Error))
    {
        Store.RemoveImportedImages(Imported);
        return false;
    }

    Bundle.UpdatedUtc = FDateTime::UtcNow().ToIso8601();
    FJJReviewTargets Snapshot;
    FString SnapshotError;
    const FString TargetLine = Store.ReadTargets(Snapshot, SnapshotError, Bundle.Take)
        ? JJAnimReviewTargets::TargetLine(Snapshot) : TEXT("대상: 사본을 읽을 수 없음");
    const FString SummaryLine = JJAnimReviewServicePrivate::SummaryLine(TargetLine, Canonical, Animation);
    if (!Store.Save(Bundle, Pose, Error, SummaryLine))
    {
        Store.RemoveImportedImages(Imported);
        return false;
    }
    Takes.Last() = Bundle;
    TArray<FString> Warnings;
    Store.Prune(Takes, Warnings);
    if (SavedId)
    {
        SavedId->Reset();
        if (Operation == TEXT("add"))
        {
            *SavedId = Bundle.Annotations.Last().AnnotationId;
        }
        else if (Operation != TEXT("delete") && Bundle.Annotations.IsValidIndex(EditedIndex))
        {
            *SavedId = Bundle.Annotations[EditedIndex].AnnotationId;
        }
    }
    return true;
}

FJJAnimReviewResponse JJAnimReviewService::Run(const FJJAnimReviewRequest& Request)
{
    FJJAnimReviewResponse Response;
    if (!IsInGameThread())
    {
        Response.Error = TEXT("JJAnimReview must be called on the game thread");
        return Response;
    }
    if (Request.JointStandard.IsSet() && !JJAnimReviewModel::IsJointStandard(Request.JointStandard.GetValue(), true))
    {
        Response.Error = TEXT("Invalid -JointStandard: ") + Request.JointStandard.GetValue();
        return Response;
    }
    FString Asset;
    FString Profile;
    FString OutputRoot;
    if (!JJAnimReviewEngineCompat::NormalizeAssetPath(Request.Asset, Asset, Response.Error)
        || (!Request.Profile.IsEmpty() && !JJAnimReviewEngineCompat::NormalizeAssetPath(Request.Profile, Profile, Response.Error))
        || !FJJAnimReviewStore::ResolveOutputRoot(Request.Output, OutputRoot, Response.Error))
    {
        return Response;
    }

    TArray<FJJReviewWeapon> Weapons;
    if (!JJAnimReviewEngineCompat::LoadWeaponSettings(Weapons, Response.Error))
    {
        return Response;
    }

    FJJAnimReviewStore Store;
    if (UAnimMontage* Montage = JJAnimReviewMontageCompat::LoadMontage(Asset))
    {
        if (Request.Sources.IsSet() || Request.Loop.IsSet() || Request.JointStandard.IsSet()
            || Request.Skip.IsSet() || Request.Notes.IsSet() || Request.bCapture)
        {
            Response.Error = TEXT("AnimMontage supports only -Profile and -Output; -Sources, -Loop, -JointStandard, -Skip, -Notes and sheet capture are unsupported.");
            return Response;
        }

        FJJReviewMontageReport Report;
        if (!Store.Open(OutputRoot, Asset, Response.Error)
            || !JJAnimReviewMontageCompat::Review(Montage, Profile, Report, Response.Error)
            || !Store.SaveMontage(JJAnimReviewMontage::Markdown(Report), Response.Error))
        {
            return Response;
        }

        Response.TakeDirectory = Store.GetTakeDirectory(FString());
        Response.ExitCode = Report.Failures.IsEmpty() ? 0 : 1;
        return Response;
    }

    TArray<FJJReviewAnnotation> RequestedNotes;
    TMap<int32, FString> ReplyPrefixes;
    if (Request.Notes.IsSet() && Request.Notes.GetValue() != TEXT("none"))
    {
        const FString ProjectDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
        const FString Filename = FPaths::ConvertRelativePathToFull(ProjectDirectory, Request.Notes.GetValue());
        FString Json;
        if (!FFileHelper::LoadFileToString(Json, *Filename))
        {
            Response.Error = TEXT("Cannot read Notes file: ") + Filename;
            return Response;
        }
        if (!JJAnimReviewNotes::ParseAINotes(Json, RequestedNotes, Response.Error, &ReplyPrefixes))
        {
            return Response;
        }
    }
    UAnimSequence* Animation = JJAnimReviewEngineCompat::LoadAnimation(Asset, Response.Error);
    if (!Animation)
    {
        return Response;
    }
    JJAnimReviewEngineCompat::FilterWeaponSettings(Animation, Asset, Weapons);
    FJJReviewBundle Bundle;
    Bundle.Asset = Asset;
    if (!JJAnimReviewEngineCompat::ResolveProfile(Animation, Profile, Bundle.ProfileSettings,
        Bundle.bEstimatedProfile, Response.Error, &Bundle.Profile))
    {
        return Response;
    }
    TArray<double> Times;
    FJJReviewPoseData Pose;
    if (!JJAnimReviewEngineCompat::GetSourceTimes(Animation, Times, Response.Error)
        || !JJAnimReviewEngineCompat::Sample(Animation, Times, Pose, Response.Error)
        || !JJAnimReviewModel::ComputeContentId(Pose, Bundle.ContentId, Response.Error))
    {
        return Response;
    }
    if (!JJAnimReviewNotes::ValidateAINotes(RequestedNotes, Pose, Response.Error))
    {
        return Response;
    }

    TArray<FJJReviewBundle> Takes;
    FJJReviewClipInfo Clip;
    FJJReviewTargets Targets;
    if (!Store.Open(OutputRoot, Asset, Response.Error)
        || !Store.ReadClip(Clip, Response.Error) || !Store.ReadTargets(Targets, Response.Error)
        || !JJAnimReviewServicePrivate::UpdateClip(Request, Animation, Clip, Response.Error)
        || !Store.ReadTakes(Takes, Response.Error))
    {
        return Response;
    }
    Bundle.Clip = Clip;
    Pose.ContentId = Bundle.ContentId;
    JJAnimReviewModel::SelectTake(Bundle, Takes.IsEmpty() ? nullptr : &Takes.Last(), FDateTime::UtcNow().ToIso8601());
    if (Bundle.Take.IsEmpty())
    {
        Response.Error = TEXT("Cannot allocate a new take: the take number exceeds int32 capacity.");
        return Response;
    }
    if (Request.Notes.IsSet()
        && !JJAnimReviewNotes::ApplyAINotes(Bundle, RequestedNotes, ReplyPrefixes, Takes, &Response.Error))
    {
        return Response;
    }
    for (const auto& Note : Bundle.Annotations)
    {
        if (JJAnimReviewNotes::Turn(Note) == EJJReviewTurn::AI && !Pose.Samples.IsEmpty()
            && JJAnimReviewNotes::EndFrame(Note) > Pose.Samples.Last().SourceFrame)
        {
            Bundle.Warnings.Add(TEXT("Carried annotation range exceeds the shorter clip; adjust its range: ") + JJAnimReviewNotes::Number(Note, Bundle.Annotations));
        }
    }
    const FString& JointStandard = JJAnimReviewModel::ResolveJointStandard(Bundle.ProfileSettings, Clip);
    FJJReviewCheckContext Context = JJAnimReviewEngineCompat::CheckContext(Animation, Bundle.ProfileSettings,
        JointStandard, !Weapons.IsEmpty());
    Context.SkipChecks = Clip.SkipChecks;
    if (Clip.Loop == TEXT("loop"))
    {
        Context.bLooping = true;
    }
    else if (Clip.Loop == TEXT("oneshot"))
    {
        Context.bLooping = false;
    }
    for (const auto& Partner : Targets.Partners)
    {
        if (Partner.Align == TEXT("attach_me"))
        {
            TArray<FString> Checks =
            {
                TEXT("foot_sliding"),
                TEXT("penetration")
            };
            if (!Weapons.IsEmpty())
            {
                Checks.Add(TEXT("weapon_floor"));
            }
            for (const FString& Check : Checks)
            {
                if (!Context.SkipChecks.ContainsByPredicate([&](const FJJReviewSkippedCheck& Skip)
                {
                    return Skip.Check == Check;
                }))
                {
                    FJJReviewSkippedCheck& Skip = Context.SkipChecks.AddDefaulted_GetRef();
                    Skip.Check = Check;
                    Skip.Reason = TEXT("자동: ") + Partner.Name + TEXT("에 붙어 발밑에 바닥이 없음");
                }
            }
            Bundle.Clip.SkipChecks = Context.SkipChecks;
            break;
        }
    }
    const FJJReviewResolvedTargets Resolved = JJAnimReviewEngineCompat::ResolveTargets(Animation, Targets);
    const FString TargetLine = JJAnimReviewWeapons::SummaryLine(JJAnimReviewTargets::TargetLine(Targets), Weapons);
    Bundle.Checks = JJAnimReviewChecks::Evaluate(Pose, Bundle.ProfileSettings, Context);
    Bundle.Checks.Append(JJAnimReviewTargets::Evaluate(Resolved, Pose, Clip.SkipChecks, Bundle.Warnings));
    Bundle.Checks.Append(JJAnimReviewWeapons::Evaluate(Asset, Weapons, Pose, Context, Bundle.ProfileSettings.GroundHeightCm));
    Bundle.Warnings.Append(Context.Warnings);
    Bundle.Findings = JJAnimReviewFindings::Group(Bundle.Checks);
    const TArray<FJJReviewFinding> Sources = JJAnimReviewServicePrivate::SourceFindings(Animation, Pose, Bundle, Context);
    TArray<FJJReviewFinding> PreviousFindings;
    const FJJReviewBundle* ComparedTake = nullptr;
    if (Bundle.bEstimatedProfile)
    {
        Bundle.Warnings.Add(TEXT("Estimated profile: verify foot/penetration bone names, ground height and thresholds."));
    }
    const int32 PreviousIndex = Takes.Num() - (Takes.Num() > 0 && Takes.Last().Take == Bundle.Take ? 2 : 1);
    if (Takes.IsValidIndex(PreviousIndex))
    {
        const FJJReviewBundle& Previous = Takes[PreviousIndex];
        if (Previous.ContentId.StartsWith(TEXT("pose_md5_v1:")))
        {
            Bundle.Warnings.Add(TEXT("Previous take uses legacy v1 root/hash policy: comparison and ghost skipped; original history retained. Create two v2 takes to compare."));
        }
        else
        {
            FJJReviewPoseData PreviousPose;
            FString ComparisonError;
            if (!Store.ReadPose(Previous, PreviousPose, ComparisonError))
            {
                Bundle.Warnings.Add(TEXT("Comparison skipped: ") + ComparisonError);
            }
            else
            {
                FJJReviewComparison Comparison = JJAnimReviewComparison::Compare(Pose, PreviousPose,
                    Bundle.ProfileSettings.IgnoredBones);
                Bundle.TakeDifferences = MoveTemp(Comparison.Differences);
                Bundle.Warnings.Append(Comparison.Warnings);
                if (JJAnimReviewServicePrivate::SameTopology(Pose, PreviousPose))
                {
                    auto PreviousChecks = JJAnimReviewChecks::Evaluate(PreviousPose, Bundle.ProfileSettings, Context);
                    TArray<FString> PreviousWarnings;
                    PreviousChecks.Append(JJAnimReviewTargets::Evaluate(Resolved, PreviousPose, Clip.SkipChecks, PreviousWarnings));
                    PreviousChecks.Append(JJAnimReviewWeapons::Evaluate(Asset, Weapons, PreviousPose, Context,
                        Bundle.ProfileSettings.GroundHeightCm));
                    PreviousFindings = JJAnimReviewFindings::Group(PreviousChecks);
                    ComparedTake = &Previous;
                    Bundle.Warnings.Add(TEXT("Compared with ") + Previous.Take + TEXT(" in component translation and parent-space rotation. Maxima may occur at different frames."));
                }
            }
        }
    }
    JJAnimReviewFindings::Compare(Bundle.Findings, Sources, ComparedTake ? &PreviousFindings : nullptr, ComparedTake, Bundle.Take);
    Bundle.CheckStatus = JJAnimReviewFindings::CheckStatus(Bundle.Findings, Bundle.Checks);
    if (!Store.SaveClip(Clip, Response.Error) || !Store.Save(Bundle, Pose, Response.Error, TargetLine))
    {
        return Response;
    }
    FString SnapshotError;
    if (!Store.SaveTargets(Targets, SnapshotError, Bundle.Take))
    {
        Bundle.Warnings.Add(SnapshotError);
        if (!Request.bCapture && !Store.Save(Bundle, Pose, Response.Error, TargetLine))
        {
            return Response;
        }
    }
    if (Request.bCapture)
    {
        FString Reason;
        const FString Filename = Store.GetTakeDirectory(Bundle.Take) / TEXT("sheet.png");
        FJJReviewCaptureSettings Capture = Request.Capture;
        if (!Bundle.bEstimatedProfile)
        {
            Capture.ForwardYawOffset = Bundle.ProfileSettings.ForwardYawOffset;
        }
        if (JJAnimReviewEngineCompat::CaptureSheetWithNotes(Animation, Pose, Capture, Bundle.Annotations,
            Filename, Reason, &Resolved, &Weapons))
        {
            Bundle.Images.AddUnique(TEXT("sheet.png"));
            if (!Reason.IsEmpty())
            {
                Bundle.Warnings.Add(Reason);
            }
        }
        else
        {
            Bundle.Warnings.Add(Reason);
        }
        if (!Store.Save(Bundle, Pose, Response.Error, TargetLine))
        {
            return Response;
        }
    }

    if (!Takes.IsEmpty() && Takes.Last().Take == Bundle.Take)
    {
        Takes.Last() = Bundle;
    }
    else
    {
        Takes.Add(Bundle);
    }
    Store.Prune(Takes, Response.Warnings);
    Response.Warnings.Append(Bundle.Warnings);
    Response.TakeDirectory = Store.GetTakeDirectory(Bundle.Take);
    Response.ExitCode = Bundle.CheckStatus == TEXT("failed") ? 1 : 0;
    return Response;
}
