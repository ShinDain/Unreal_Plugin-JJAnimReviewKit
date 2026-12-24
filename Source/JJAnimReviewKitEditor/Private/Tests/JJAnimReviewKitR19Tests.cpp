#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimSequence.h"
#include "Editor.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "IAnimationEditor.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "JJAnimReviewComparison.h"
#include "JJAnimReviewEditing.h"
#include "JJAnimReviewEngineCompat.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewNoteInput.h"
#include "JJAnimReviewNotes.h"
#include "JJAnimReviewService.h"
#include "JJAnimReviewStore.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/SecureHash.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

namespace JJAnimReviewKitR19TestsPrivate
{
    constexpr EAutomationTestFlags R19TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

    const FString R19Content = TEXT("pose_md5_v2:00000000000000000000000000000019");
    const FString R19Fake = TEXT("/Game/ClaudeTest/Fake.Fake");
    const FString R19Idle = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Idle.Tutorial_Idle");

    FJJReviewBundle R19Bundle(int32 TakeNumber = 3)
    {
        FJJReviewBundle Bundle;
        Bundle.Asset = R19Fake;
        Bundle.Clip.Asset = R19Fake;
        Bundle.TakeNumber = TakeNumber;
        Bundle.Take = FString::Printf(TEXT("take_%d"), TakeNumber);
        Bundle.ContentId = R19Content;
        Bundle.CreatedUtc = TEXT("2026-12-25T00:00:00Z");
        Bundle.UpdatedUtc = Bundle.CreatedUtc;
        return Bundle;
    }

    FJJReviewAnnotation R19Note(const TCHAR* Id, const TCHAR* Author, const TCHAR* Text, int32 Frame = 12, int32 End = 20)
    {
        FJJReviewAnnotation Note;
        Note.AnnotationId = Id;
        Note.Author = Author;
        Note.Text = Text;
        Note.Frame = Frame;
        Note.EndFrame = End;
        Note.Bones = { TEXT("hand_l") };
        Note.Bone = TEXT("hand_l");
        Note.AuthoredTake = TEXT("take_3");
        Note.AuthoredContentId = R19Content;
        return Note;
    }

    FJJReviewReply R19Say(const TCHAR* Author, const TCHAR* Text, int32 Frame = -1, int32 End = -1)
    {
        FJJReviewReply Reply;
        Reply.Author = Author;
        Reply.Take = TEXT("take_3");
        Reply.Text = Text;
        Reply.Frame = Frame;
        Reply.EndFrame = End;
        return Reply;
    }

    FString R19Json(const FJJReviewBundle& Bundle)
    {
        FString Json;
        JJAnimReviewModel::ToJson(Bundle, Json);
        return Json;
    }

    TSharedPtr<FJsonObject> R19Parse(const FString& Json)
    {
        TSharedPtr<FJsonObject> Object;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        return Object;
    }

    FString R19Write(const TSharedPtr<FJsonObject>& Object)
    {
        FString Out;
        FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Out));
        return Out;
    }

    bool R19Reads(const FString& Json, FJJReviewBundle& Bundle, FString& Error)
    {
        Error.Reset();
        Bundle = FJJReviewBundle();
        return JJAnimReviewModel::FromJson(Json, Bundle, Error) && JJAnimReviewModel::ValidateBundle(Bundle, Error);
    }

    FString R19Str(const FJsonObject& Object, const TCHAR* Field)
    {
        FString Value;
        Object.TryGetStringField(Field, Value);
        return Value;
    }

    int32 R19Int(const FJsonObject& Object, const TCHAR* Field, int32 Fallback = -1)
    {
        double Value = Fallback;
        Object.TryGetNumberField(Field, Value);
        return static_cast<int32>(Value);
    }

    TArray<FString> R19Strings(const FJsonObject& Object, const TCHAR* Field)
    {
        TArray<FString> Result;
        Object.TryGetStringArrayField(Field, Result);
        return Result;
    }

    int32 R19ArrayNum(const FJsonObject& Object, const TCHAR* Field)
    {
        const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
        return Object.TryGetArrayField(Field, Values) ? Values->Num() : 0;
    }

    FString R19Md5(const FString& File)
    {
        return LexToString(FMD5Hash::HashFile(*File));
    }

    TMap<FString, FString> R19Snapshot(const FString& Directory)
    {
        TArray<FString> Files;
        IFileManager::Get().FindFilesRecursive(Files, *Directory, TEXT("*"), true, false);
        TMap<FString, FString> Result;
        for (const FString& File : Files)
        {
            if (!File.EndsWith(TEXT(".writer.lock")))
            {
                Result.Add(File, R19Md5(File));
            }
        }
        return Result;
    }

    FString R19Text(const FString& Path)
    {
        FString Text;
        FFileHelper::LoadFileToString(Text, *Path);
        Text.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
        return Text;
    }

    void R19SaveUtf8(const FString& Text, const FString& Path)
    {
        FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }

    FString R19NotesJson(const FString& Items)
    {
        return TEXT("{\"schemaVersion\":1,\"notes\":[") + Items + TEXT("]}");
    }

    FString R19Reply(const TCHAR* Number, const TCHAR* Text, const TCHAR* Extra = TEXT(""))
    {
        return FString::Printf(TEXT("{\"reply\":\"%s\",\"text\":\"%s\"%s}"), Number, Text, Extra);
    }

    FJJReviewNewImage R19Png(const FColor& Color)
    {
        FImage Image(4, 3, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
        for (FColor& Pixel : Image.AsBGRA8())
        {
            Pixel = Color;
        }
        FJJReviewNewImage Result;
        FImageUtils::CompressImage(Result.Png, TEXT("png"), Image);
        return Result;
    }

    bool R19ApplyNotes(FJJReviewBundle& Bundle, const FString& Items, FString& Error,
        TConstArrayView<FJJReviewBundle> Takes = {})
    {
        TArray<FJJReviewAnnotation> Notes;
        TMap<int32, FString> Prefixes;
        Error.Reset();
        return JJAnimReviewNotes::ParseAINotes(R19NotesJson(Items), Notes, Error, &Prefixes)
            && JJAnimReviewNotes::ApplyAINotes(Bundle, Notes, Prefixes, Takes, &Error);
    }

    const FJJReviewAnnotation* R19Find(const TArray<FJJReviewAnnotation>& Notes, const FString& Id)
    {
        return Notes.FindByPredicate([&](const FJJReviewAnnotation& Note)
        {
            return Note.AnnotationId == Id;
        });
    }

    // ---- saved record comparison ----

    struct FR19Counts
    {
        TMap<int32, int32> Records;
        int32 Notes = 0;
        int32 Answers = 0;
        int32 AIImageNotes = 0;
        int32 Images = 0;
        int32 PoseNotes = 0;
        int32 PoseInstructions = 0;
        int32 TailRead = 0;
        int32 TailKept = 0;
        int32 NoTail = 0;
        int32 EmptyText = 0;
        int32 Suffixes = 0;
        int32 MaxPosePerNote = 0;
        int32 MissingImageFiles = 0;
    };

    // Numbers of one "<bone> parent-space delta: move(a,b,c)cm; rotate axis(d,e,f) Gdeg;" line.
    bool R19TailNumbers(const FString& Line, TArray<double>& Out)
    {
        const int32 Move = Line.Find(TEXT("move("));
        if (Move == INDEX_NONE)
        {
            return false;
        }
        FString Rest = Line.Mid(Move + 5);
        for (const TCHAR* Token : { TEXT(")cm; rotate axis("), TEXT(")"), TEXT("deg;") })
        {
            Rest.ReplaceInline(Token, TEXT(","));
        }
        TArray<FString> Parts;
        Rest.ParseIntoArray(Parts, TEXT(","), true);
        for (const FString& Part : Parts)
        {
            const FString Value = Part.TrimStartAndEnd();
            if (!Value.IsEmpty())
            {
                Out.Add(FCString::Atod(*Value));
            }
        }
        return Out.Num() == 7;
    }

    // Returns an empty string when nothing of the record was lost.
    FString R19Compare(const FJsonObject& Old, const FJJReviewBundle& Bundle, const FString& AssetFolder, FR19Counts& Counts)
    {
        const int32 Version = R19Int(Old, TEXT("schemaVersion"));
        int32 Checks = 0;
        const TArray<TSharedPtr<FJsonValue>>* OldChecks = nullptr;
        if (Old.TryGetArrayField(TEXT("checks"), OldChecks))
        {
            for (const auto& Check : *OldChecks)
            {
                Checks += R19Str(*Check->AsObject(), TEXT("check")) == TEXT("take_difference") ? 0 : 1;
            }
        }
        const TArray<TSharedPtr<FJsonValue>>* Notes = nullptr;
        if (!Old.TryGetArrayField(TEXT("annotations"), Notes) || Notes->Num() != Bundle.Annotations.Num())
        {
            return TEXT("annotation count differs");
        }
        if (Bundle.SchemaVersion != 6 || !Bundle.TakeDifferences.IsEmpty())
        {
            return TEXT("not migrated to v6 or take differences kept");
        }
        if (Bundle.Images != R19Strings(Old, TEXT("images")) || Bundle.Warnings != R19Strings(Old, TEXT("warnings"))
            || Bundle.Checks.Num() != Checks || Bundle.Findings.Num() != R19ArrayNum(Old, TEXT("findings")))
        {
            return TEXT("bundle images/warnings/checks/findings differ");
        }
        for (int32 Index = 0; Index < Notes->Num(); ++Index)
        {
            const FJsonObject& Raw = *(*Notes)[Index]->AsObject();
            const FJJReviewAnnotation& Note = Bundle.Annotations[Index];
            const FString Where = FString::Printf(TEXT("note %d: "), Index);
            ++Counts.Notes;
            const FString Author = R19Str(Raw, TEXT("author"));
            const FString Reply = R19Str(Raw, TEXT("reply"));
            const TArray<FString> Images = R19Strings(Raw, TEXT("images"));
            Counts.Images += Images.Num();
            for (const FString& Image : Images)
            {
                Counts.MissingImageFiles += IFileManager::Get().FileExists(*(AssetFolder / Image)) ? 0 : 1;
            }
            const int32 Frame = R19Int(Raw, TEXT("frame"), 0);
            const int32 End = R19Int(Raw, TEXT("endFrame"), -1);
            if (Note.AnnotationId != R19Str(Raw, TEXT("annotationId")) || Note.Status != R19Str(Raw, TEXT("status"))
                || Note.Author != Author || Note.Frame != Frame || Note.EndFrame != (End == -1 ? Frame : End)
                || Note.AuthoredTake != R19Str(Raw, TEXT("authoredTake"))
                || Note.AuthoredContentId != R19Str(Raw, TEXT("authoredContentId"))
                || Note.GroupName != R19Str(Raw, TEXT("groupName")) || Note.Bones.Num() != R19ArrayNum(Raw, TEXT("bones")))
            {
                return Where + TEXT("identity, status, range, origin or bones differ");
            }

            const bool bUserReply = !Reply.IsEmpty() || (Author == TEXT("ai") && !Images.IsEmpty());
            if (bUserReply)
            {
                Counts.Answers += Reply.IsEmpty() ? 0 : 1;
                Counts.AIImageNotes += Author == TEXT("ai") && !Images.IsEmpty() ? 1 : 0;
                if (Note.Replies.Num() != 1 || !Note.Replies[0].Author.IsEmpty() || !Note.Replies[0].Take.IsEmpty()
                    || Note.Replies[0].Frame != -1 || Note.Replies[0].EndFrame != -1
                    || !Note.Replies[0].Text.Equals(Reply, ESearchCase::CaseSensitive)
                    || Note.Replies[0].Images != Images || !Note.Images.IsEmpty())
                {
                    return Where + TEXT("answer or answer images lost");
                }
            }
            else if (!Note.Replies.IsEmpty() || Note.Images != Images)
            {
                return Where + TEXT("unexpected reply or image change");
            }

            const FString OldText = R19Str(Raw, TEXT("text"));
            FString Expected = OldText;
            const TArray<TSharedPtr<FJsonValue>>* Pose = nullptr;
            Raw.TryGetArrayField(TEXT("poseInstructions"), Pose);
            const int32 PoseCount = Pose ? Pose->Num() : 0;
            if (Note.PoseInstructions.Num() != PoseCount || !Note.PoseResults.IsEmpty())
            {
                return Where + TEXT("pose instruction count differs or results invented");
            }
            const int32 Marker = OldText.Find(TEXT(" [Preview pose instruction; parent-space]"), ESearchCase::CaseSensitive);
            bool bRead = false;
            if (PoseCount > 0)
            {
                ++Counts.PoseNotes;
                Counts.PoseInstructions += PoseCount;
                Counts.MaxPosePerNote = FMath::Max(Counts.MaxPosePerNote, PoseCount);
                bRead = Note.PoseInstructions.ContainsByPredicate([](const FJJReviewPoseDifference& Item)
                {
                    return !FVector(Item.RotationAxis.X, Item.RotationAxis.Y, Item.RotationAxis.Z).IsNearlyZero()
                        || !FVector(Item.MoveCm.X, Item.MoveCm.Y, Item.MoveCm.Z).IsNearlyZero();
                });
                TArray<FString> Lines;
                if (Marker != INDEX_NONE)
                {
                    OldText.Mid(Marker).ParseIntoArrayLines(Lines);
                }
                Counts.NoTail += Marker == INDEX_NONE ? 1 : 0;
                Counts.TailRead += bRead ? 1 : 0;
                Counts.TailKept += !bRead && Marker != INDEX_NONE ? 1 : 0;
                if (bRead)
                {
                    Expected = OldText.Left(Marker);
                    if (Lines.Num() != PoseCount + 1)
                    {
                        return Where + TEXT("tail removed although its line count does not match");
                    }
                }
                for (int32 Item = 0; Item < PoseCount; ++Item)
                {
                    const FJsonObject& Source = *(*Pose)[Item]->AsObject();
                    const FJJReviewPoseDifference& Target = Note.PoseInstructions[Item];
                    if (Target.Bone.ToString() != R19Str(Source, TEXT("bone")) || Target.Frame != R19Int(Source, TEXT("frame"), 0))
                    {
                        return Where + TEXT("pose instruction bone/frame differs");
                    }
                    if (!bRead)
                    {
                        double Degrees = 0;
                        Source.TryGetNumberField(TEXT("rotationDegrees"), Degrees);
                        if (!FMath::IsNearlyEqual(Target.RotationDegrees, Degrees, 1.e-6))
                        {
                            return Where + TEXT("unread tail changed the old angle");
                        }
                        continue;
                    }
                    TArray<double> V;
                    if (!R19TailNumbers(Lines[Item + 1], V) || !Lines[Item + 1].StartsWith(Target.Bone.ToString())
                        || !FMath::IsNearlyEqual(Target.MoveCm.X, V[0], 1.e-6) || !FMath::IsNearlyEqual(Target.MoveCm.Y, V[1], 1.e-6)
                        || !FMath::IsNearlyEqual(Target.MoveCm.Z, V[2], 1.e-6) || !FMath::IsNearlyEqual(Target.RotationAxis.X, V[3], 1.e-6)
                        || !FMath::IsNearlyEqual(Target.RotationAxis.Y, V[4], 1.e-6) || !FMath::IsNearlyEqual(Target.RotationAxis.Z, V[5], 1.e-6)
                        || !FMath::IsNearlyEqual(Target.RotationDegrees, V[6], 1.e-6))
                    {
                        return Where + TEXT("pose tail numbers not moved into the fields: ") + Lines[Item + 1];
                    }
                }
            }
            const FString Direction = R19Str(Raw, TEXT("direction"));
            const FString Amount = R19Str(Raw, TEXT("amount"));
            if (!Direction.IsEmpty() || Amount == TEXT("much"))
            {
                ++Counts.Suffixes;
                FString Detail = Direction.IsEmpty() ? FString() : TEXT("방향 ") + Direction;
                if (!Amount.IsEmpty())
                {
                    Detail += (Detail.IsEmpty() ? TEXT("") : TEXT(", ")) + Amount;
                }
                Expected += TEXT(" (") + Detail + TEXT(")");
            }
            if (!Note.Text.Equals(Expected, ESearchCase::CaseSensitive))
            {
                return Where + TEXT("text differs: [") + Expected + TEXT("] became [") + Note.Text + TEXT("]");
            }
            Counts.EmptyText += Note.Text.IsEmpty() ? 1 : 0;
        }
        return FString();
    }

    // ---- widgets ----

    void R19Collect(const TSharedRef<SWidget>& Widget, const TCHAR* Type, TArray<TSharedRef<SWidget>>& Found)
    {
        if (Widget->GetType() == FName(Type))
        {
            Found.Add(Widget);
        }
        FChildren* Children = Widget->GetChildren();
        for (int32 Index = 0; Index < Children->Num(); ++Index)
        {
            R19Collect(Children->GetChildAt(Index), Type, Found);
        }
    }

    TArray<FString> R19Buttons(const TSharedRef<SWidget>& Root, TArray<TSharedRef<SWidget>>* OutButtons = nullptr)
    {
        // Bound text is only refreshed by a prepass, which a headless run does not do on its own.
        Root->MarkPrepassAsDirty();
        Root->SlatePrepass(1.0f);
        TArray<TSharedRef<SWidget>> Buttons;
        R19Collect(Root, TEXT("SButton"), Buttons);
        TArray<FString> Labels;
        for (const TSharedRef<SWidget>& Button : Buttons)
        {
            TArray<TSharedRef<SWidget>> Texts;
            R19Collect(Button, TEXT("STextBlock"), Texts);
            Labels.Add(Texts.IsEmpty() ? FString() : static_cast<STextBlock&>(Texts[0].Get()).GetText().ToString());
        }
        if (OutButtons)
        {
            *OutButtons = Buttons;
        }
        return Labels;
    }

    bool R19Click(const TSharedRef<SWidget>& Root, const FString& Part)
    {
        TArray<TSharedRef<SWidget>> Buttons;
        const TArray<FString> Labels = R19Buttons(Root, &Buttons);
        for (int32 Index = 0; Index < Labels.Num(); ++Index)
        {
            if (Labels[Index].Contains(Part))
            {
                static_cast<SButton&>(Buttons[Index].Get()).SimulateClick();
                return true;
            }
        }
        return false;
    }

    // The note draft notice comes after the clip direction one; both carry the same label.
    bool R19ClickLast(const TSharedRef<SWidget>& Root, const FString& Label)
    {
        TArray<TSharedRef<SWidget>> Buttons;
        const TArray<FString> Labels = R19Buttons(Root, &Buttons);
        const int32 Index = Labels.FindLast(Label);
        if (Index == INDEX_NONE)
        {
            return false;
        }
        static_cast<SButton&>(Buttons[Index].Get()).SimulateClick();
        return true;
    }

    bool R19Shows(const TSharedRef<SWidget>& Root, const FString& Part)
    {
        Root->MarkPrepassAsDirty();
        Root->SlatePrepass(1.0f);
        TArray<TSharedRef<SWidget>> Texts;
        R19Collect(Root, TEXT("STextBlock"), Texts);
        return Texts.ContainsByPredicate([&](const TSharedRef<SWidget>& Text)
        {
            return static_cast<STextBlock&>(Text.Get()).GetText().ToString().Contains(Part);
        });
    }

    // ---- synthetic poses ----

    FJJReviewPoseData R19Pose(const TArray<FName>& Bones, const TArray<int32>& Parents, const TArray<TArray<FTransform>>& Frames)
    {
        FJJReviewPoseData Pose;
        Pose.BoneNames = Bones;
        Pose.ParentIndices = Parents;
        Pose.DurationSeconds = (Frames.Num() - 1) / 30.0;
        for (int32 Index = 0; Index < Frames.Num(); ++Index)
        {
            FJJReviewPoseSample& Sample = Pose.Samples.AddDefaulted_GetRef();
            Sample.SourceFrame = Index;
            Sample.TimeSeconds = Index / 30.0;
            Sample.RootMotion = FJJReviewTransform::FromTransform(FTransform::Identity);
            for (const FTransform& Transform : Frames[Index])
            {
                Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(Transform));
            }
        }
        return Pose;
    }
}

using namespace JJAnimReviewKitR19TestsPrivate;

// Reads every record under Saved/JJAnimReview through the product path. Never writes there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR19RecordsTest, "JJAnimReviewKit.R19.SavedRecords", R19TestFlags)

bool FJJAnimReviewR19RecordsTest::RunTest(const FString& Parameters)
{
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("JJAnimReview"));
    TArray<FString> Files;
    IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("review.json"), true, false);
    Files.RemoveAll([](const FString& File)
    {
        return File.Contains(TEXT("ClaudeTests"));
    });
    if (Files.IsEmpty())
    {
        AddInfo(TEXT("No saved records on this machine; skipped."));
        return true;
    }
    TMap<FString, FString> Before;
    for (const FString& File : Files)
    {
        Before.Add(File, R19Md5(File));
    }

    FR19Counts Counts;
    int32 Failed = 0;
    for (const FString& File : Files)
    {
        FString Json;
        FString Error;
        FJJReviewBundle Bundle;
        FFileHelper::LoadFileToString(Json, *File);
        const TSharedPtr<FJsonObject> Old = R19Parse(Json);
        if (!Old)
        {
            AddError(TEXT("Not JSON: ") + File);
            continue;
        }
        const int32 Version = R19Int(*Old, TEXT("schemaVersion"));
        ++Counts.Records.FindOrAdd(Version);
        if (Version < 2)
        {
            // Schema 1 was not readable before R19 either.
            continue;
        }
        if (!R19Reads(Json, Bundle, Error))
        {
            ++Failed;
            AddError(FString::Printf(TEXT("Unreadable v%d %s: %s"), Version, *File, *Error));
            continue;
        }
        FString Lost;
        if (Version < 6)
        {
            Lost = R19Compare(*Old, Bundle, FPaths::GetPath(FPaths::GetPath(File)), Counts);
        }
        const FString Written = R19Json(Bundle);
        FJJReviewBundle Back;
        if (Lost.IsEmpty() && (!R19Reads(Written, Back, Error) || R19Json(Back) != Written))
        {
            Lost = TEXT("v6 round trip differs: ") + Error;
        }
        if (!Lost.IsEmpty())
        {
            ++Failed;
            AddError(File + TEXT(": ") + Lost);
        }
        const FString Markdown = JJAnimReviewModel::MakeMarkdown(Bundle);
        if (FTCHARToUTF8(*Markdown).Length() > 6000 || !Markdown.Contains(TEXT("differences=")))
        {
            AddError(TEXT("Summary budget or footer broken: ") + File);
        }
    }

    TArray<FJJReviewBundle> Latest;
    int32 Unreadable = 0;
    FString ScanError;
    TestTrue(TEXT("Latest scan: ") + ScanError, FJJAnimReviewStore::ScanLatest(TEXT(""), Latest, Unreadable, ScanError));
    TestEqual(TEXT("No unreadable latest take"), Unreadable, 0);
    for (const auto& Pair : Before)
    {
        if (R19Md5(Pair.Key) != Pair.Value)
        {
            AddError(TEXT("A saved record changed while reading: ") + Pair.Key);
        }
    }

    FString Versions;
    for (const auto& Pair : Counts.Records)
    {
        Versions += FString::Printf(TEXT("v%d=%d "), Pair.Key, Pair.Value);
    }
    AddInfo(FString::Printf(TEXT("R19RECORDS files=%d %sfailed=%d notes=%d answers=%d aiImageNotes=%d imageRefs=%d missingImageFiles=%d poseNotes=%d poseInstructions=%d maxPosePerNote=%d tailRead=%d tailKept=%d noTail=%d emptyText=%d directionSuffixes=%d latestScanned=%d"),
        Files.Num(), *Versions, Failed, Counts.Notes, Counts.Answers, Counts.AIImageNotes, Counts.Images, Counts.MissingImageFiles,
        Counts.PoseNotes, Counts.PoseInstructions, Counts.MaxPosePerNote, Counts.TailRead, Counts.TailKept, Counts.NoTail,
        Counts.EmptyText, Counts.Suffixes, Latest.Num()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR19MigrationTest, "JJAnimReviewKit.R19.MigrationRules", R19TestFlags)

bool FJJAnimReviewR19MigrationTest::RunTest(const FString& Parameters)
{
    FJJReviewBundle Source = R19Bundle();
    Source.Annotations = { R19Note(TEXT("plain"), TEXT(""), TEXT("plain")), R19Note(TEXT("asked"), TEXT("ai"), TEXT("asked")),
        R19Note(TEXT("posed"), TEXT(""), TEXT("")), R19Note(TEXT("broken"), TEXT(""), TEXT("")) };
    auto AsV5 = [&]()
    {
        const TSharedPtr<FJsonObject> Object = R19Parse(R19Json(Source));
        Object->SetNumberField(TEXT("schemaVersion"), 5);
        Object->SetArrayField(TEXT("poseDifferences"), {});
        const TSharedPtr<FJsonObject> Checks = Object->GetObjectField(TEXT("profileSettings"))->GetObjectField(TEXT("checks"));
        Checks->SetObjectField(TEXT("socket_drift"), MakeShared<FJsonObject>());
        Object->GetObjectField(TEXT("profileSettings"))->SetArrayField(TEXT("socketBonePairs"), {});
        for (const auto& Value : Object->GetArrayField(TEXT("annotations")))
        {
            const TSharedPtr<FJsonObject> Note = Value->AsObject();
            Note->RemoveField(TEXT("replies"));
            Note->RemoveField(TEXT("poseResults"));
            Note->SetStringField(TEXT("reply"), TEXT(""));
            Note->SetStringField(TEXT("direction"), TEXT(""));
            Note->SetStringField(TEXT("amount"), TEXT("little"));
            Note->SetBoolField(TEXT("bFromPreviousVersion"), false);
        }
        return Object;
    };
    auto At = [](const TSharedPtr<FJsonObject>& Object, int32 Index)
    {
        return Object->GetArrayField(TEXT("annotations"))[Index]->AsObject();
    };
    auto Pose = [](const TCHAR* Bone)
    {
        auto Value = MakeShared<FJsonObject>();
        Value->SetStringField(TEXT("bone"), Bone);
        Value->SetNumberField(TEXT("frame"), 12);
        Value->SetNumberField(TEXT("translationCm"), 0.0);
        Value->SetNumberField(TEXT("rotationDegrees"), 84.0);
        return MakeShared<FJsonValueObject>(Value);
    };
    const FString Head = TEXT(" [Preview pose instruction; parent-space]");
    const FString Line = TEXT("\nupperarm_l parent-space delta: move(+0.00,-1.50,+0.00)cm; rotate axis(+0.12,-0.98,+0.15) 84.1deg;");

    const TSharedPtr<FJsonObject> Old = AsV5();
    At(Old, 0)->SetStringField(TEXT("direction"), TEXT("+Z"));
    At(Old, 0)->SetStringField(TEXT("amount"), TEXT("much"));
    At(Old, 1)->SetArrayField(TEXT("images"), { MakeShared<FJsonValueString>(TEXT("notes/asked/1.png")) });
    At(Old, 2)->SetStringField(TEXT("text"), TEXT("팔") + Head + Line);
    At(Old, 2)->SetArrayField(TEXT("poseInstructions"), { Pose(TEXT("upperarm_l")) });
    At(Old, 3)->SetStringField(TEXT("text"), TEXT("다리") + Head + Line);
    At(Old, 3)->SetArrayField(TEXT("poseInstructions"), { Pose(TEXT("upperarm_l")), Pose(TEXT("lowerarm_l")) });

    FJJReviewBundle Loaded;
    FString Error;
    if (!TestTrue(TEXT("v5 reads: ") + Error, R19Reads(R19Write(Old), Loaded, Error) && Loaded.Annotations.Num() == 4))
    {
        AddInfo(Error);
        return false;
    }
    TestEqual(TEXT("Direction and much survive in the text"), Loaded.Annotations[0].Text, FString(TEXT("plain (방향 +Z, much)")));
    const FJJReviewAnnotation& Asked = Loaded.Annotations[1];
    TestTrue(TEXT("Images of an AI note become a user message"), Asked.Images.IsEmpty() && Asked.Replies.Num() == 1
        && Asked.Replies[0].Author.IsEmpty() && Asked.Replies[0].Text.IsEmpty() && Asked.Replies[0].Images.Num() == 1);
    const FJJReviewAnnotation& Posed = Loaded.Annotations[2];
    TestTrue(TEXT("Readable tail moves into fields"), Posed.Text == TEXT("팔") && Posed.PoseInstructions.Num() == 1
        && Posed.PoseInstructions[0].MoveCm.Y == -1.5 && Posed.PoseInstructions[0].RotationAxis.Y == -0.98
        && Posed.PoseInstructions[0].RotationDegrees == 84.1);
    const FJJReviewAnnotation& Broken = Loaded.Annotations[3];
    TestTrue(TEXT("A partly readable tail keeps the text and the old angle"), Broken.Text == TEXT("다리") + Head + Line
        && Broken.PoseInstructions.Num() == 2 && Broken.PoseInstructions[0].RotationDegrees == 84.0
        && Broken.PoseInstructions[0].MoveCm.Y == 0 && Broken.PoseInstructions[0].RotationAxis.Y == 0);

    for (const TCHAR* Field : { TEXT("replies"), TEXT("poseResults") })
    {
        const TSharedPtr<FJsonObject> Mixed = AsV5();
        At(Mixed, 0)->SetArrayField(Field, {});
        TestFalse(FString::Printf(TEXT("v5 already holding %s is refused"), Field), R19Reads(R19Write(Mixed), Loaded, Error));
    }

    auto Refused = [&](const TCHAR* Label, TFunctionRef<void(FJJReviewAnnotation&)> Change)
    {
        FJJReviewBundle Bad = R19Bundle();
        Bad.Annotations = { R19Note(TEXT("a"), TEXT(""), TEXT("a")) };
        Change(Bad.Annotations[0]);
        FString Reason;
        TestFalse(Label, JJAnimReviewModel::ValidateBundle(Bad, Reason));
    };
    Refused(TEXT("Unknown message author"), [](FJJReviewAnnotation& Note) { Note.Replies.Add(R19Say(TEXT("bot"), TEXT("x"))); });
    Refused(TEXT("Empty message"), [](FJJReviewAnnotation& Note) { Note.Replies.Add(R19Say(TEXT(""), TEXT(""))); });
    Refused(TEXT("Half range"), [](FJJReviewAnnotation& Note) { Note.Replies.Add(R19Say(TEXT(""), TEXT("x"), 3, -1)); });
    Refused(TEXT("Reversed range"), [](FJJReviewAnnotation& Note) { Note.Replies.Add(R19Say(TEXT(""), TEXT("x"), 5, 3)); });
    Refused(TEXT("AI attachment"), [](FJJReviewAnnotation& Note)
    {
        Note.Replies.Add(R19Say(TEXT("ai"), TEXT("x")));
        Note.Replies[0].Images = { TEXT("notes/a/1.png") };
    });
    Refused(TEXT("Unsafe reply image path"), [](FJJReviewAnnotation& Note)
    {
        Note.Replies.Add(R19Say(TEXT(""), TEXT("x")));
        Note.Replies[0].Images = { TEXT("../x.png") };
    });
    FJJReviewBundle Empty = R19Bundle();
    Empty.Annotations = { R19Note(TEXT("a"), TEXT(""), TEXT("")) };
    TestTrue(TEXT("An empty first message stays legal: ") + Error, JJAnimReviewModel::ValidateBundle(Empty, Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR19ConversationTest, "JJAnimReviewKit.R19.TurnRangeAndSummary", R19TestFlags)

bool FJJAnimReviewR19ConversationTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewNotes;
    FJJReviewAnnotation Talk = R19Note(TEXT("a1b2c3d4"), TEXT(""), TEXT("첫지시"), 32, 106);
    TestTrue(TEXT("A new instruction is the AI's turn"), Turn(Talk) == EJJReviewTurn::AI && InstructionCount(Talk) == 1);
    Talk.Replies.Add(R19Say(TEXT("ai"), TEXT("옛AI답"), 40, 50));
    TestTrue(TEXT("After the AI it is the user's turn"), Turn(Talk) == EJJReviewTurn::User);
    TestTrue(TEXT("The range follows the last message that has one"), Range(Talk) == FIntPoint(40, 50));
    Talk.Replies.Add(R19Say(TEXT(""), TEXT("두번째지시")));
    Talk.Replies.Add(R19Say(TEXT("ai"), TEXT("새AI답")));
    Talk.Replies.Add(R19Say(TEXT(""), TEXT("세번째지시")));
    TestTrue(TEXT("Again the AI's turn, third instruction"), Turn(Talk) == EJJReviewTurn::AI && InstructionCount(Talk) == 3);
    TestTrue(TEXT("Messages without a range keep it, the first range stays"), Range(Talk) == FIntPoint(40, 50) && Talk.Frame == 32 && Talk.EndFrame == 106);
    TestEqual(TEXT("Range text"), RangeText(Talk), FString(TEXT("40–50f")));

    const TArray<FJJReviewAnnotation> Same = { Talk, R19Note(TEXT("A1B2C3D9"), TEXT(""), TEXT("x")) };
    TestEqual(TEXT("Colliding numbers grow"), Number(Same[0], Same), FString(TEXT("#A1B2C3D4")));
    TestEqual(TEXT("Six characters when unique"), Number(Talk, { Talk }), FString(TEXT("#A1B2C3")));

    FJJReviewBundle Bundle = R19Bundle();
    FJJReviewAnnotation Waiting = R19Note(TEXT("bbbbbb00"), TEXT("ai"), TEXT("기다리는질문"));
    FJJReviewAnnotation Approved = R19Note(TEXT("cccccc00"), TEXT("ai"), TEXT("승인질문"));
    Approved.Status = TEXT("resolved");
    FJJReviewAnnotation Finished = R19Note(TEXT("dddddd00"), TEXT("ai"), TEXT("끝난질문"));
    Finished.Replies.Add(R19Say(TEXT(""), TEXT("끝난답")));
    Finished.Status = TEXT("resolved");
    Bundle.Annotations = { Waiting, Approved, Finished, Talk };
    Bundle.Warnings = { TEXT("Compared with take_2 in component translation."), TEXT("Take durations differ: 길이 2.50→2.70초."), TEXT("other warning") };
    for (int32 Index = 0; Index < 7; ++Index)
    {
        FJJReviewTakeDifference& Difference = Bundle.TakeDifferences.AddDefaulted_GetRef();
        Difference.Part = FString::Printf(TEXT("부위%d"), Index);
        Difference.StartFrame = 44;
        Difference.EndFrame = 67;
        Difference.Bone = TEXT("lowerarm_r");
        Difference.Frame = 56;
        Difference.MoveCm = 25.3;
        Difference.RotationDegrees = 77;
    }
    const FString Md = JJAnimReviewModel::MakeMarkdown(Bundle);
    const int32 User = Md.Find(TEXT("## 사용자 지시 (고칠 것)"));
    const int32 Pending = Md.Find(TEXT("## 답을 기다리는 중 (고치지 않는다)"));
    const int32 Ok = Md.Find(TEXT("## 승인됨 (바꾸지 않는다)"));
    const int32 Done = Md.Find(TEXT("## 끝난 지시 (다시 반영하지 않는다)"));
    if (!TestTrue(TEXT("Four sections in order:\n") + Md, User >= 0 && User < Pending && Pending < Ok && Ok < Done))
    {
        return false;
    }
    const FString UserPart = Md.Mid(User, Pending - User);
    TestTrue(TEXT("Instruction shape:\n") + UserPart, UserPart.Contains(TEXT("- #A1B2C3 40–50f [hand_l] 지시 3번째"))
        && UserPart.Contains(TEXT("사용자(take_3): 첫지시")) && UserPart.Contains(TEXT("사용자(take_3): 두번째지시"))
        && UserPart.Contains(TEXT("AI(take_3): 새AI답")) && !UserPart.Contains(TEXT("옛AI답")) && UserPart.Contains(TEXT("세번째지시")));
    TestTrue(TEXT("Waiting holds the question"), Md.Mid(Pending, Ok - Pending).Contains(TEXT("기다리는질문")));
    TestTrue(TEXT("Approved: last message is the AI's"), Md.Mid(Ok, Done - Ok).Contains(TEXT("승인질문")));
    TestTrue(TEXT("Finished: only the user's last message"), Md.Mid(Done).Contains(TEXT("끝난답")) && !Md.Contains(TEXT("끝난질문")));
    TestTrue(TEXT("Comparison header warning stays out"), !Md.Contains(TEXT("Compared with")) && Md.Contains(TEXT("other warning")));
    TestTrue(TEXT("Duration line leads the differences:\n") + Md, Md.Contains(TEXT("## 테이크 차이\n길이 2.50→2.70초.")));
    TestTrue(TEXT("Difference line"), Md.Contains(TEXT("- 부위0 44–67f 최대 25.3cm 77도 (lowerarm_r 56f)")));
    TestTrue(TEXT("Five difference lines, the rest counted apart:\n") + Md, Md.Contains(TEXT("부위4")) && !Md.Contains(TEXT("부위5"))
        && Md.Contains(TEXT("Omitted: 0. failures=0 warnings=0 notes=0 differences=2 other=0.")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR19ReplyTest, "JJAnimReviewKit.R19.AIReply", R19TestFlags)

bool FJJAnimReviewR19ReplyTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewNotes;
    FString Error;
    FJJReviewBundle Old = R19Bundle(1);
    FJJReviewAnnotation Finished = R19Note(TEXT("eeeeee00"), TEXT(""), TEXT("finished"));
    Finished.Status = TEXT("resolved");
    Old.Annotations = { Finished };
    const TArray<FJJReviewBundle> Takes = { Old };
    FJJReviewBundle Bundle = R19Bundle();
    Bundle.Annotations = { R19Note(TEXT("aaaaaa11"), TEXT(""), TEXT("instruction"), 10, 20),
        R19Note(TEXT("bbbbbb11"), TEXT("ai"), TEXT("question")), R19Note(TEXT("abcdef11"), TEXT(""), TEXT("one")),
        R19Note(TEXT("abcdef22"), TEXT(""), TEXT("two")) };

    auto Untouched = [&](const TCHAR* Label, const FString& Items, const TCHAR* Part)
    {
        FJJReviewBundle Copy = Bundle;
        const FString Before = R19Json(Copy);
        TestFalse(FString::Printf(TEXT("%s is an error"), Label), R19ApplyNotes(Copy, Items, Error, Takes));
        TestTrue(FString::Printf(TEXT("%s: %s"), Label, *Error), Error.Contains(Part));
        TestEqual(FString::Printf(TEXT("%s changes nothing"), Label), R19Json(Copy), Before);
    };
    const FString Good = R19Reply(TEXT("aaaaaa"), TEXT("fixed"));
    Untouched(TEXT("Unknown number"), Good + TEXT(",") + R19Reply(TEXT("999999"), TEXT("x")), TEXT("999999"));
    Untouched(TEXT("Ambiguous number"), Good + TEXT(",") + R19Reply(TEXT("abcdef"), TEXT("x")), TEXT("abcdef"));
    Untouched(TEXT("Two answers to one"), Good + TEXT(",") + R19Reply(TEXT("#AAAAAA11"), TEXT("y")), TEXT("Duplicate"));
    Untouched(TEXT("AI first message"), Good + TEXT(",") + R19Reply(TEXT("bbbbbb"), TEXT("x")), TEXT("bbbbbb"));
    Untouched(TEXT("Bones on a reply"), R19Reply(TEXT("aaaaaa"), TEXT("x"), TEXT(",\"bones\":[\"hand_l\"]")), TEXT("item 1"));
    Untouched(TEXT("Five characters"), R19Reply(TEXT("aaaaa"), TEXT("x")), TEXT("six"));

    FJJReviewBundle Work = Bundle;
    TestTrue(TEXT("Reply by # and capitals: ") + Error, R19ApplyNotes(Work, R19Reply(TEXT("#AAAAAA"), TEXT("fixed")), Error, Takes));
    const FJJReviewAnnotation* Talk = R19Find(Work.Annotations, TEXT("aaaaaa11"));
    TestTrue(TEXT("AI message added without a range"), Talk && Talk->Replies.Num() == 1 && Talk->Replies[0].Author == TEXT("ai")
        && Talk->Replies[0].Take == TEXT("take_3") && Talk->Replies[0].Frame == -1 && Talk->Replies[0].EndFrame == -1
        && Turn(*Talk) == EJJReviewTurn::User && Range(*Talk) == FIntPoint(10, 20));
    TestTrue(TEXT("Unanswered warning lists the others: ") + FString::Join(Work.Warnings, TEXT("|")),
        FString::Join(Work.Warnings, TEXT("|")).Contains(TEXT("답하지 않은 지시: #ABCDEF1, #ABCDEF2")));
    TestTrue(TEXT("Again with another text: ") + Error, R19ApplyNotes(Work, R19Reply(TEXT("aaaaaa"), TEXT("fixed again"), TEXT(",\"frame\":30")), Error, Takes));
    Talk = R19Find(Work.Annotations, TEXT("aaaaaa11"));
    TestTrue(TEXT("The AI message is replaced, not stacked"), Talk && Talk->Replies.Num() == 1
        && Talk->Replies[0].Text == TEXT("fixed again") && Range(*Talk) == FIntPoint(30, 30));
    TestTrue(TEXT("none keeps every conversation with a user message"), R19ApplyNotes(Work, TEXT("{\"frame\":0,\"text\":\"unrelated\"}"), Error, Takes));
    Work.Warnings.Reset();
    TestTrue(TEXT("none"), JJAnimReviewNotes::ApplyAINotes(Work, {}));
    TestTrue(TEXT("Only the AI-only questions went"), Work.Annotations.Num() == 3 && R19Find(Work.Annotations, TEXT("aaaaaa11"))
        && !R19Find(Work.Annotations, TEXT("bbbbbb11")));

    Work = Bundle;
    TestTrue(TEXT("A finished conversation is skipped: ") + Error, R19ApplyNotes(Work, R19Reply(TEXT("eeeeee"), TEXT("late")), Error, Takes));
    TestTrue(TEXT("...and not brought back, with a warning"), !R19Find(Work.Annotations, TEXT("eeeeee00"))
        && FString::Join(Work.Warnings, TEXT("|")).Contains(TEXT("#eeeeee")));

    Work = Bundle;
    TestTrue(TEXT("Overlapping question: ") + Error, R19ApplyNotes(Work, TEXT("{\"frame\":15,\"bones\":[\"hand_l\"],\"text\":\"again?\"}"), Error, Takes));
    const FString Overlap = TEXT("새 질문 1번이 열린 지시 #AAAAAA과 겹칩니다. 그 지시에 대한 답이면 \"reply\"로 적으세요.");
    TestTrue(TEXT("Overlap warning: ") + FString::Join(Work.Warnings, TEXT("|")), Work.Warnings.Contains(Overlap));
    Work.Warnings.Reset();
    TestTrue(TEXT("Same list again"), R19ApplyNotes(Work, TEXT("{\"frame\":15,\"bones\":[\"hand_l\"],\"text\":\"again?\"}"), Error, Takes));
    TestFalse(TEXT("A question already stored is not warned again"), Work.Warnings.Contains(Overlap));

    TArray<FString> Items;
    for (int32 Index = 0; Index < 51; ++Index)
    {
        Items.Add(R19Reply(TEXT("aaaaaa"), TEXT("x")));
    }
    TArray<FJJReviewAnnotation> Parsed;
    TMap<int32, FString> Prefixes;
    TestFalse(TEXT("51 replies are refused"), ParseAINotes(R19NotesJson(FString::Join(Items, TEXT(","))), Parsed, Error, &Prefixes));
    Items.Pop();
    for (int32 Index = 0; Index < 10; ++Index)
    {
        Items.Add(FString::Printf(TEXT("{\"frame\":%d,\"text\":\"q\"}"), Index));
    }
    TestTrue(TEXT("50 replies and 10 questions: ") + Error, ParseAINotes(R19NotesJson(FString::Join(Items, TEXT(","))), Parsed, Error, &Prefixes));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR19ServiceTest, "JJAnimReviewKit.R19.ReplyRunKeepsFiles", R19TestFlags)

bool FJJAnimReviewR19ServiceTest::RunTest(const FString& Parameters)
{
    const FString Output = TEXT("ClaudeTests_R19_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FString Root;
    FString Error;
    FJJAnimReviewStore::ResolveOutputRoot(Output, Root, Error);
    const FString Directory = Root / JJAnimReviewModel::AssetDirectoryKey(R19Idle);
    const FString NotesFile = Root / TEXT("notes.json");
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Root, false, true);
    };
    FJJAnimReviewRequest Request;
    Request.Asset = R19Idle;
    Request.Output = Output;
    FJJAnimReviewResponse Response = JJAnimReviewService::Run(Request);
    if (!TestTrue(TEXT("Plain run: ") + Response.Error, Response.ExitCode != 2))
    {
        return false;
    }
    {
        FJJAnimReviewStore Store;
        TArray<FJJReviewBundle> Takes;
        FJJReviewPoseData Pose;
        if (!TestTrue(TEXT("Seed opens: ") + Error, Store.Open(Output, R19Idle, Error) && Store.ReadTakes(Takes, Error) && Store.ReadPose(Takes.Last(), Pose, Error)))
        {
            return false;
        }
        FJJReviewBundle Seed = Takes.Last();
        for (const TCHAR* Id : { TEXT("abcdef11"), TEXT("abcdef22"), TEXT("aaaaaa11") })
        {
            FJJReviewAnnotation Note = R19Note(Id, TEXT(""), Id, 0, 2);
            Note.AuthoredTake = Seed.Take;
            Note.AuthoredContentId = Seed.ContentId;
            Seed.Annotations.Add(Note);
        }
        TestTrue(TEXT("Seeded: ") + Error, Store.Save(Seed, Pose, Error));
    }
    const TMap<FString, FString> Before = R19Snapshot(Directory);
    Request.Notes = NotesFile;
    Request.Loop = TEXT("loop");
    Request.Skip = TEXT("pop:reason");
    const FString Good = R19Reply(TEXT("aaaaaa"), TEXT("fixed"));
    for (const FString& Items : { R19Reply(TEXT("999999"), TEXT("x")), Good + TEXT(",") + R19Reply(TEXT("abcdef"), TEXT("x")), Good + TEXT(",") + Good })
    {
        R19SaveUtf8(R19NotesJson(Items), NotesFile);
        Response = JJAnimReviewService::Run(Request);
        TestEqual(TEXT("Execution error: ") + Response.Error, Response.ExitCode, 2);
        TestTrue(TEXT("Every file is byte-identical"), R19Snapshot(Directory).OrderIndependentCompareEqual(Before));
    }

    R19SaveUtf8(R19NotesJson(Good), NotesFile);
    Response = JJAnimReviewService::Run(Request);
    TestTrue(TEXT("Reply run: ") + Response.Error, Response.ExitCode != 2);
    const FString Warnings = FString::Join(Response.Warnings, TEXT("|"));
    TestTrue(TEXT("Response lists unanswered instructions: ") + Warnings, Warnings.Contains(TEXT("답하지 않은 지시: #ABCDEF1, #ABCDEF2")));
    FJJAnimReviewStore Store;
    TArray<FJJReviewBundle> Takes;
    if (!TestTrue(TEXT("Read back: ") + Error, Store.OpenReadOnly(Output, R19Idle, Error) && Store.ReadTakes(Takes, Error) && !Takes.IsEmpty()))
    {
        return false;
    }
    const FJJReviewAnnotation* Talk = R19Find(Takes.Last().Annotations, TEXT("aaaaaa11"));
    TestTrue(TEXT("Reply saved"), Talk && Talk->Replies.Num() == 1 && Talk->Replies[0].Author == TEXT("ai"));
    TestTrue(TEXT("Warning stored in review.json"), FString::Join(Takes.Last().Warnings, TEXT("|")).Contains(TEXT("답하지 않은 지시")));
    const FString Summary = R19Text(Directory / Takes.Last().Take / TEXT("review.md"));
    TestTrue(TEXT("Summary waits for the user:\n") + Summary, Summary.Contains(TEXT("## 답을 기다리는 중")) && Summary.Contains(TEXT("fixed")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR19EditingTest, "JJAnimReviewKit.R19.Editing", R19TestFlags)

bool FJJAnimReviewR19EditingTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewEditing;
    FString Error;
    FJJReviewBundle Bundle = R19Bundle();
    FJJReviewAnnotation User = R19Note(TEXT("uuuuuu00"), TEXT(""), TEXT("first"), 500, 510);
    User.AuthoredTake = TEXT("take_1");
    User.AuthoredContentId = TEXT("pose_md5_v2:00000000000000000000000000000001");
    Bundle.Annotations = { User };
    auto Write = [&](const TCHAR* Operation, const TCHAR* Text, int32 Frame = -1, int32 End = -1, const TArray<FString>& Images = {})
    {
        FJJReviewAnnotation Input = Bundle.Annotations[0];
        Input.Text = Text;
        Input.Frame = Frame;
        Input.EndFrame = End;
        Input.Images = Images;
        Input.Replies.Reset();
        Error.Reset();
        return Apply(Bundle, Input, Operation, Error);
    };
    TestTrue(TEXT("First message is edited with update"), EditTarget(Bundle.Annotations[0]) == EJJReviewEditTarget::First);
    TestFalse(TEXT("No reply to a lone user message"), Write(TEXT("reply"), TEXT("x")));
    TestTrue(TEXT("Update of an older take: ") + Error, Write(TEXT("update"), TEXT("edited"), 1, 2));
    TestTrue(TEXT("Same ID, origin moves to now"), Bundle.Annotations.Num() == 1 && Bundle.Annotations[0].AnnotationId == TEXT("uuuuuu00")
        && Bundle.Annotations[0].AuthoredTake == TEXT("take_3") && Bundle.Annotations[0].AuthoredContentId == R19Content);

    Bundle.Annotations[0].Replies.Add(R19Say(TEXT("ai"), TEXT("done")));
    Bundle.Annotations[0].Status = TEXT("resolved");
    TestTrue(TEXT("Append"), EditTarget(Bundle.Annotations[0]) == EJJReviewEditTarget::Append);
    TestFalse(TEXT("An empty continuation is an error"), Write(TEXT("reply"), TEXT("  ")));
    TestEqual(TEXT("...and adds nothing"), Bundle.Annotations[0].Replies.Num(), 1);
    TestFalse(TEXT("update is refused once there are replies"), Write(TEXT("update"), TEXT("x"), 1, 2));
    TestTrue(TEXT("Continue: ") + Error, Write(TEXT("reply"), TEXT("again"), 4, 6));
    TestTrue(TEXT("Appended, reopened, ranged"), Bundle.Annotations[0].Replies.Num() == 2 && Bundle.Annotations[0].Status == TEXT("open")
        && Bundle.Annotations[0].Replies[1].Take == TEXT("take_3") && JJAnimReviewNotes::Range(Bundle.Annotations[0]) == FIntPoint(4, 6));
    Bundle.Annotations[0].Status = TEXT("resolved");
    TestTrue(TEXT("Last"), EditTarget(Bundle.Annotations[0]) == EJJReviewEditTarget::Last);
    TestTrue(TEXT("Same text"), Write(TEXT("reply"), TEXT("again")));
    TestTrue(TEXT("Unchanged stays confirmed with its range"), Bundle.Annotations[0].Status == TEXT("resolved")
        && Bundle.Annotations[0].Replies.Num() == 2 && Bundle.Annotations[0].Replies[1].Frame == 4);
    TestTrue(TEXT("Changed text"), Write(TEXT("reply"), TEXT("again!")));
    TestTrue(TEXT("Own message is replaced and reopens"), Bundle.Annotations[0].Status == TEXT("open")
        && Bundle.Annotations[0].Replies.Num() == 2 && Bundle.Annotations[0].Replies[1].Text == TEXT("again!"));
    TestTrue(TEXT("Image only: ") + Error, Write(TEXT("reply"), TEXT(""), -1, -1, { TEXT("notes/uuuuuu00/1.png") }));
    TestEqual(TEXT("Image-only message stays"), Bundle.Annotations[0].Replies.Num(), 2);
    Bundle.Annotations[0].Status = TEXT("resolved");
    TestTrue(TEXT("Emptied: ") + Error, Write(TEXT("reply"), TEXT("")));
    TestTrue(TEXT("The message is removed, resolved stays"), Bundle.Annotations[0].Replies.Num() == 1
        && Bundle.Annotations[0].Status == TEXT("resolved"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR19ImageTest, "JJAnimReviewKit.R19.ReplyImagesAndCleanup", R19TestFlags)

bool FJJAnimReviewR19ImageTest::RunTest(const FString& Parameters)
{
    FString Root;
    FString Error;
    FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error);
    const FString Directory = Root / JJAnimReviewModel::AssetDirectoryKey(R19Idle);
    if (!TestFalse(TEXT("No real review folder for the engine test clip"), IFileManager::Get().DirectoryExists(*Directory)))
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Directory, false, true);
    };
    FJJAnimReviewRequest Request;
    Request.Asset = R19Idle;
    const FJJAnimReviewResponse Run = JJAnimReviewService::Run(Request);
    FJJReviewBundle Bundle;
    TArray<FJJReviewBundle> Takes;
    auto Latest = [&]()
    {
        JJAnimReviewService::ReadLatest(R19Idle, Bundle, Takes, Error);
        return Bundle.Annotations.IsEmpty() ? FJJReviewAnnotation() : Bundle.Annotations[0];
    };
    Latest();
    FJJReviewAnnotation User;
    User.Text = TEXT("instruction");
    if (!TestTrue(TEXT("Add with image: ") + Run.Error + Error, JJAnimReviewService::EditAnnotationWithImages(R19Idle, Bundle.ContentId,
        User, TEXT("add"), { R19Png(FColor::Red) }, Error)))
    {
        return false;
    }
    FJJReviewAnnotation Note = Latest();
    TestEqual(TEXT("Added image sits on the first message"), Note.Images.Num(), 1);
    FJJAnimReviewRequest Answer = Request;
    Answer.Notes = Directory / TEXT("reply.json");
    R19SaveUtf8(R19NotesJson(R19Reply(*Note.AnnotationId, TEXT("done"))), Answer.Notes.GetValue());
    const FJJAnimReviewResponse Replied = JJAnimReviewService::Run(Answer);
    TestTrue(TEXT("AI reply: ") + Replied.Error, Replied.ExitCode != 2);

    Note = Latest();
    FJJReviewAnnotation Input = Note;
    Input.Text.Reset();
    Input.Images.Reset();
    Input.Replies.Reset();
    Input.Frame = Input.EndFrame = INDEX_NONE;
    TestTrue(TEXT("Image-only answer: ") + Error, JJAnimReviewService::EditAnnotationWithImages(R19Idle, Bundle.ContentId,
        Input, TEXT("reply"), { R19Png(FColor::Blue) }, Error));
    Note = Latest();
    if (!TestTrue(TEXT("Image belongs to the new message, not the first"), Note.Images.Num() == 1 && Note.Replies.Num() == 2
        && Note.Replies[1].Images.Num() == 1 && Note.Replies[1].Text.IsEmpty()))
    {
        return false;
    }
    const FString ReplyImage = Directory / Note.Replies[1].Images[0];
    TestTrue(TEXT("File written under notes/<id>"), IFileManager::Get().FileExists(*ReplyImage) && Note.Replies[1].Images[0].StartsWith(TEXT("notes/") + Note.AnnotationId));
    TestTrue(TEXT("Cleanup keeps folders referenced only by replies"), JJAnimReviewNotes::UnreferencedImageFolders({ Note.AnnotationId }, { Bundle }).IsEmpty());
    FJJReviewBundle OnlyReply = Bundle;
    OnlyReply.Annotations[0].Images.Reset();
    TestTrue(TEXT("...even without a first-message image"), JJAnimReviewNotes::UnreferencedImageFolders({ Note.AnnotationId }, { OnlyReply }).IsEmpty());
    JJAnimReviewService::Run(Request);
    TestTrue(TEXT("Reply image survives another run"), IFileManager::Get().FileExists(*ReplyImage));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR19PoseTest, "JJAnimReviewKit.R19.PoseInstructionResults", R19TestFlags)

bool FJJAnimReviewR19PoseTest::RunTest(const FString& Parameters)
{
    const TArray<FName> Bones = { TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), TEXT("thigh_r"), TEXT("calf_r"), TEXT("foot_r") };
    const TArray<int32> Parents = { INDEX_NONE, 0, 1, INDEX_NONE, 3, 4 };
    auto At = [](double X, double Y, double Z)
    {
        return FTransform(FVector(X, Y, Z));
    };
    TArray<FTransform> Before = { At(0, 0, 0), At(30, 0, 0), At(55, 0, 0), At(0, 0, 50), At(0, 0, 25), At(0, 0, 0) };
    const FQuat ParentTurn(FVector::UpVector, FMath::DegreesToRadians(30.0));
    const FQuat Original(FVector::ForwardVector, FMath::DegreesToRadians(20.0));
    Before[0].SetRotation(ParentTurn);
    Before[1].SetRotation(ParentTurn * Original);
    TArray<FTransform> After = Before;
    const FQuat Change(FVector(0.2, 0.9, 0.1).GetSafeNormal(), FMath::DegreesToRadians(50.0));
    After[1].SetRotation(ParentTurn * (Change * Original));
    After[2].SetLocation(FVector(30, 25, 0));
    After[5].SetLocation(FVector(0, 0.9, 0));
    const FJJReviewPoseData Pose = R19Pose(Bones, Parents, { Before });
    FJJReviewPoseSample Preview = R19Pose(Bones, Parents, { After }).Samples[0];

    const TArray<FJJReviewPoseDifference> Differences = JJAnimReviewEditing::PoseInstructions(Pose, Preview);
    const FJJReviewPoseDifference* Lower = Differences.FindByPredicate([](const FJJReviewPoseDifference& Item)
    {
        return Item.Bone == TEXT("lowerarm_l");
    });
    if (TestNotNull(TEXT("lowerarm instruction"), Lower))
    {
        const FQuat Read(FVector(Lower->RotationAxis.X, Lower->RotationAxis.Y, Lower->RotationAxis.Z),
            FMath::DegreesToRadians(Lower->RotationDegrees));
        TestTrue(TEXT("New rotation = difference * original (parent space)"), (Read * Original).AngularDistance(Change * Original) < 0.001
            && FMath::IsNearlyEqual(Lower->RotationDegrees, 50.0, 0.01));
    }

    const TArray<FJJReviewPoseResult> Results = JJAnimReviewEditing::PoseResults(Pose, Preview);
    TArray<FString> Names;
    for (const FJJReviewPoseResult& Result : Results)
    {
        Names.Add(Result.Bone.ToString());
    }
    TestEqual(TEXT("Elbow (bend) and hand (move); a 0.9cm foot is left out"), FString::Join(Names, TEXT(",")), FString(TEXT("lowerarm_l,hand_l")));
    if (Results.Num() == 2)
    {
        TestTrue(TEXT("Bend before straight, after 90; hand has none"), FMath::IsNearlyEqual(Results[0].BendBefore, 0.0, 0.01)
            && FMath::IsNearlyEqual(Results[0].BendAfter, 90.0, 0.01) && Results[1].BendBefore == -1 && Results[1].BendAfter == -1);
    }
    Preview.ComponentTransforms[5] = FJJReviewTransform::FromTransform(At(0, 1.2, 0));
    TestTrue(TEXT("1.2cm is listed"), JJAnimReviewEditing::PoseResults(Pose, Preview).ContainsByPredicate([](const FJJReviewPoseResult& Result)
    {
        return Result.Bone == TEXT("foot_r");
    }));

    FJJReviewAnnotation Note;
    FJJReviewPoseResult Hand;
    Hand.Bone = TEXT("hand_l");
    Hand.MoveCm = { -0.4, 12, 5 };
    FJJReviewPoseResult Elbow;
    Elbow.Bone = TEXT("lowerarm_l");
    Elbow.BendBefore = 84;
    Elbow.BendAfter = 32;
    Note.PoseResults = { Hand, Elbow };
    TestTrue(TEXT("Character directions: ") + JJAnimReviewNotes::PoseText(Note, 90),
        JJAnimReviewNotes::PoseText(Note, 90).Contains(TEXT("포즈 결과: 왼손 앞 12cm 위 5cm, 왼팔꿈치 굽힘 84→32도")));
    Note.PoseResults[0].MoveCm = { -3, 0, -2 };
    TestTrue(TEXT("Right and down: ") + JJAnimReviewNotes::PoseText(Note, 90), JJAnimReviewNotes::PoseText(Note, 90).Contains(TEXT("왼손 오른 3cm 아래 2cm")));
    Note.PoseResults.Reset();
    FJJReviewPoseDifference Unread;
    Unread.Bone = TEXT("upperarm_l");
    Unread.RotationDegrees = 84.1;
    Note.PoseInstructions = { Unread };
    TestTrue(TEXT("Old unread record shows the angle only: ") + JJAnimReviewNotes::PoseText(Note, 90),
        JJAnimReviewNotes::PoseText(Note, 90).EndsWith(TEXT("수치를 그대로 따르지 않는다): upperarm_l 84.1deg")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR19DifferenceTest, "JJAnimReviewKit.R19.TakeDifferenceByPart", R19TestFlags)

bool FJJAnimReviewR19DifferenceTest::RunTest(const FString& Parameters)
{
    const TArray<FName> Bones = { TEXT("root"), TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), TEXT("thumb_01_l"), TEXT("upperarm_twist_01_l"), TEXT("head"), TEXT("neck_01") };
    const TArray<int32> Parents = { INDEX_NONE, 0, 1, 2, 3, 1, 0, 0 };
    auto At = [](double X)
    {
        return FTransform(FVector(X, 0, 100));
    };
    const TArray<FTransform> Rest = { FTransform::Identity, At(0), At(30), At(55), At(60), At(10), At(-20), At(-40) };
    TArray<TArray<FTransform>> Old;
    Old.Init(Rest, 4);
    TArray<TArray<FTransform>> Now = Old;
    const FQuat Turn(FVector::UpVector, FMath::DegreesToRadians(10.0));
    for (int32 Frame : { 1, 2 })
    {
        for (int32 Bone : { 1, 2, 3, 4 })
        {
            FTransform& Transform = Now[Frame][Bone];
            Transform.SetLocation(Turn.RotateVector(Rest[Bone].GetLocation() - Rest[1].GetLocation()) + Rest[1].GetLocation());
            Transform.SetRotation(Turn);
        }
        Now[Frame][5].SetLocation(FVector(10, 40, 100));
    }
    // The head is over the line by rotation; the neck stays under it but moves farther (0.9cm), which is the part's largest.
    Now[3][7].SetLocation(Rest[7].GetLocation() + FVector(0, 0.9, 0));
    Now[3][6].SetRotation(FQuat(FVector::UpVector, FMath::DegreesToRadians(10.0)));
    Now[3][6].SetLocation(Rest[6].GetLocation() + FVector(0, 0.6, 0));
    const FJJReviewComparison Result = JJAnimReviewComparison::Compare(R19Pose(Bones, Parents, Now), R19Pose(Bones, Parents, Old));
    auto Part = [&](const TCHAR* Name)
    {
        return Result.Differences.FindByPredicate([&](const FJJReviewTakeDifference& Item)
        {
            return Item.Part == Name;
        });
    };
    TestEqual(TEXT("Arm, fingers, head (twist ignored, root unchanged)"), Result.Differences.Num(), 3);
    const FJJReviewTakeDifference* Arm = Part(TEXT("왼팔"));
    const FJJReviewTakeDifference* Fingers = Part(TEXT("왼손가락"));
    const FJJReviewTakeDifference* Head = Part(TEXT("머리"));
    if (!TestTrue(TEXT("Parts found"), Arm && Fingers && Head))
    {
        return false;
    }
    const double HandCm = 2 * 55 * FMath::Sin(FMath::DegreesToRadians(5.0));
    TestTrue(FString::Printf(TEXT("Arm %d-%d %.2fcm %.2fdeg %s"), Arm->StartFrame, Arm->EndFrame, Arm->MoveCm, Arm->RotationDegrees, *Arm->Bone.ToString()),
        Arm->StartFrame == 1 && Arm->EndFrame == 2 && FMath::IsNearlyEqual(Arm->MoveCm, HandCm, 0.01)
        && FMath::IsNearlyEqual(Arm->RotationDegrees, 10.0, 0.01) && Arm->Bone == TEXT("hand_l"));
    TestTrue(FString::Printf(TEXT("A child that only followed has no rotation: %.2fdeg"), Fingers->RotationDegrees), Fingers->RotationDegrees < 0.01);
    TestTrue(TEXT("Ordered by severity"), Result.Differences[0].Part == TEXT("왼손가락"));
    TestTrue(FString::Printf(TEXT("Head 3f, 10 degrees: %.2fdeg"), Head->RotationDegrees), Head->StartFrame == 3 && Head->EndFrame == 3
        && FMath::IsNearlyEqual(Head->RotationDegrees, 10.0, 0.01));
    TestTrue(FString::Printf(TEXT("Head largest movement is 0.9cm as in parts.py: got %.2fcm"), Head->MoveCm), FMath::IsNearlyEqual(Head->MoveCm, 0.9, 0.01));
    return true;
}

// Optional: -JJR19Reference=<json made from Docs/AI/Claude/scripts/take-diff/parts.py>. Reads pose.json only.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR19ReferenceTest, "JJAnimReviewKit.R19.TakeDifferenceReference", R19TestFlags)

bool FJJAnimReviewR19ReferenceTest::RunTest(const FString& Parameters)
{
    FString File;
    FString Json;
    if (!FParse::Value(FCommandLine::Get(), TEXT("JJR19Reference="), File) || !FFileHelper::LoadFileToString(Json, *File))
    {
        AddInfo(TEXT("No -JJR19Reference= file; skipped."));
        return true;
    }
    const TSharedPtr<FJsonObject> Object = R19Parse(Json);
    if (!TestTrue(TEXT("Reference parses"), Object.IsValid()))
    {
        return false;
    }
    int32 Pairs = 0;
    int32 Rows = 0;
    int32 PartMismatch = 0;
    int32 RangeMismatch = 0;
    int32 BoneMismatch = 0;
    int32 CmOver = 0;
    int32 DegreesOver = 0;
    double MaxCm = 0;
    double MaxDegrees = 0;
    TArray<FString> Examples;
    for (const auto& Value : Object->GetArrayField(TEXT("pairs")))
    {
        const TSharedPtr<FJsonObject> Pair = Value->AsObject();
        FJJReviewPoseData Poses[2];
        const TCHAR* Fields[] = { TEXT("current"), TEXT("previous") };
        bool bLoaded = true;
        for (int32 Index = 0; Index < 2; ++Index)
        {
            FString PoseJson;
            FString Error;
            bLoaded &= FFileHelper::LoadFileToString(PoseJson, *Pair->GetStringField(Fields[Index]))
                && JJAnimReviewModel::FromJson(PoseJson, Poses[Index], Error);
        }
        if (!TestTrue(TEXT("Pose pair loads: ") + Pair->GetStringField(TEXT("current")), bLoaded))
        {
            continue;
        }
        ++Pairs;
        FJJReviewComparison Result = JJAnimReviewComparison::Compare(Poses[0], Poses[1]);
        Result.Differences.RemoveAll([](const FJJReviewTakeDifference& Item)
        {
            return Item.Part == TEXT("기타");
        });
        const auto& Expected = Pair->GetArrayField(TEXT("rows"));
        PartMismatch += FMath::Abs(Expected.Num() - Result.Differences.Num());
        for (const auto& Row : Expected)
        {
            const TSharedPtr<FJsonObject> Item = Row->AsObject();
            const FString Name = Item->GetStringField(TEXT("part"));
            const FJJReviewTakeDifference* Found = Result.Differences.FindByPredicate([&](const FJJReviewTakeDifference& Difference)
            {
                return Difference.Part == Name;
            });
            ++Rows;
            if (!Found)
            {
                ++PartMismatch;
                Examples.Add(TEXT("missing ") + Name + TEXT(" ") + Pair->GetStringField(TEXT("current")));
                continue;
            }
            const double Cm = FMath::Abs(Found->MoveCm - Item->GetNumberField(TEXT("cm")));
            const double Degrees = FMath::Abs(Found->RotationDegrees - Item->GetNumberField(TEXT("deg")));
            MaxCm = FMath::Max(MaxCm, Cm);
            MaxDegrees = FMath::Max(MaxDegrees, Degrees);
            CmOver += Cm > 0.05 ? 1 : 0;
            DegreesOver += Degrees > 0.1 ? 1 : 0;
            RangeMismatch += Found->StartFrame != R19Int(*Item, TEXT("start")) || Found->EndFrame != R19Int(*Item, TEXT("end")) ? 1 : 0;
            const bool bTie = Item->GetArrayField(TEXT("ties")).ContainsByPredicate([&](const TSharedPtr<FJsonValue>& Tie)
            {
                return Tie->AsString() == FString::Printf(TEXT("%s@%d"), *Found->Bone.ToString(), Found->Frame);
            });
            if (!bTie)
            {
                ++BoneMismatch;
                if (Examples.Num() < 8)
                {
                    Examples.Add(FString::Printf(TEXT("%s: %s %df, reference %s %df (%s)"), *Name, *Found->Bone.ToString(), Found->Frame,
                        *Item->GetStringField(TEXT("bone")), R19Int(*Item, TEXT("frame")), *Pair->GetStringField(TEXT("current"))));
                }
            }
        }
    }
    AddInfo(FString::Printf(TEXT("R19REFERENCE pairs=%d rows=%d partMismatch=%d rangeMismatch=%d boneMismatch=%d maxCm=%.4f maxDeg=%.4f cmOver0.05=%d degOver0.1=%d"),
        Pairs, Rows, PartMismatch, RangeMismatch, BoneMismatch, MaxCm, MaxDegrees, CmOver, DegreesOver));
    for (const FString& Example : Examples)
    {
        AddInfo(TEXT("R19REFERENCE ") + Example);
    }
    TestEqual(TEXT("Parts agree"), PartMismatch, 0);
    TestEqual(TEXT("Ranges agree"), RangeMismatch, 0);
    TestEqual(TEXT("Representative bone and frame agree"), BoneMismatch, 0);
    TestEqual(TEXT("Largest cm agrees"), CmOver, 0);
    TestEqual(TEXT("Largest degrees agree"), DegreesOver, 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR19TabTest, "JJAnimReviewKit.R19.Tab", R19TestFlags)

bool FJJAnimReviewR19TabTest::RunTest(const FString& Parameters)
{
    FString Root;
    FString Error;
    FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error);
    const FString Directory = Root / JJAnimReviewModel::AssetDirectoryKey(R19Idle);
    if (!TestFalse(TEXT("No real review folder for the engine test clip"), IFileManager::Get().DirectoryExists(*Directory)))
    {
        return false;
    }
    const TStrongObjectPtr<UAnimSequence> Idle(JJAnimReviewEngineCompat::LoadAnimation(R19Idle, Error));
    auto* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
    if (!TestTrue(TEXT("Clip and editor are available"), Idle.IsValid() && Subsystem))
    {
        return false;
    }
    const FString TempRoot = Root / (TEXT("ClaudeTests_R19_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    Subsystem->OpenEditorForAsset(Idle.Get());
    ON_SCOPE_EXIT
    {
        Subsystem->CloseAllEditorsForAsset(Idle.Get());
        IFileManager::Get().DeleteDirectory(*Directory, false, true);
        IFileManager::Get().DeleteDirectory(*TempRoot, false, true);
    };
    IAssetEditorInstance* Instance = Subsystem->FindEditorForAsset(Idle.Get(), false);
    if (!TestNotNull(TEXT("Animation editor opened"), Instance))
    {
        return false;
    }
    const TSharedRef<IAnimationEditor> Editor = StaticCastSharedRef<IAnimationEditor>(static_cast<IAnimationEditor*>(Instance)->AsShared());
    JJAnimReviewEngineCompat::OpenAnnotations(TWeakPtr<IAnimationEditor>(Editor));
    const TSharedPtr<SDockTab> Dock = Editor->GetTabManager()->FindExistingLiveTab(FTabId(TEXT("JJAnimReview.Annotations")));
    if (!TestTrue(TEXT("The tab opened"), Dock.IsValid()))
    {
        return false;
    }
    const TSharedRef<SWidget> Tab = Dock->GetContent();
    TArray<TSharedRef<SWidget>> Inputs;
    R19Collect(Tab, TEXT("SJJAnimReviewNoteInput"), Inputs);
    if (!TestEqual(TEXT("Direction input and note input"), Inputs.Num(), 2))
    {
        return false;
    }
    SJJAnimReviewNoteInput& Input = static_cast<SJJAnimReviewNoteInput&>(Inputs[1].Get());
    auto Set = [&](const TCHAR* Text)
    {
        TArray<TSharedRef<SWidget>> Boxes;
        R19Collect(Input.AsShared(), TEXT("SMultiLineEditableTextBox"), Boxes);
        if (TestEqual(TEXT("Text box of the note input"), Boxes.Num(), 1))
        {
            static_cast<SMultiLineEditableTextBox&>(Boxes[0].Get()).SetText(FText::FromString(Text));
        }
    };
    auto Get = [&]()
    {
        return Input.GetText().ToString();
    };
    FJJReviewBundle Bundle;
    TArray<FJJReviewBundle> Takes;
    auto Disk = [&](const FString& FirstText)
    {
        JJAnimReviewService::ReadLatest(R19Idle, Bundle, Takes, Error);
        const FJJReviewAnnotation* Found = Bundle.Annotations.FindByPredicate([&](const FJJReviewAnnotation& Note)
        {
            return Note.Text == FirstText;
        });
        return Found ? *Found : FJJReviewAnnotation();
    };
    FJJAnimReviewRequest Request;
    Request.Asset = R19Idle;
    auto Ai = [&](const FString& Items)
    {
        Request.Notes = TempRoot / TEXT("notes.json");
        R19SaveUtf8(R19NotesJson(Items), Request.Notes.GetValue());
        const FJJAnimReviewResponse Response = JJAnimReviewService::Run(Request);
        TestTrue(TEXT("AI run: ") + Response.Error, Response.ExitCode != 2);
        R19Click(Tab, TEXT("새로고침"));
    };
    const FString Question = TEXT("질문가나다");
    const FString Mine = TEXT("사용자지시라마바");

    JJAnimReviewService::Run(Request);
    R19Click(Tab, TEXT("새로고침"));
    Set(*Mine);
    R19Click(Tab, TEXT("현재 위치에 추가"));
    Ai(TEXT("{\"frame\":1,\"text\":\"") + Question + TEXT("\"}"));

    TestTrue(TEXT("Select the question"), R19Click(Tab, Question));
    TestTrue(TEXT("Continuation: save-answer button, empty input"), R19Buttons(Tab).Contains(TEXT("답변 저장")) && Get().IsEmpty());
    Set(TEXT("쓰던답변"));
    TestTrue(TEXT("Select my note"), R19Click(Tab, Mine));
    TestTrue(TEXT("Own last message: edit button holding its text"), R19Buttons(Tab).Contains(TEXT("글 수정")) && Get() == Mine);
    R19Click(Tab, TEXT("글 수정"));
    TestTrue(TEXT("The other conversation's draft is not written here"), Disk(Mine).Text == Mine && Disk(Mine).Replies.IsEmpty()
        && Disk(Question).Replies.IsEmpty());
    R19Click(Tab, Question);
    TestEqual(TEXT("The draft comes back to its own conversation"), Get(), FString(TEXT("쓰던답변")));
    R19Click(Tab, TEXT("답변 저장"));
    FJJReviewAnnotation Talk = Disk(Question);
    TestTrue(TEXT("Answer saved without a range"), Talk.Replies.Num() == 1 && Talk.Replies[0].Text == TEXT("쓰던답변") && Talk.Replies[0].Frame == -1);
    TestTrue(TEXT("Now it is my message to edit"), R19Buttons(Tab).Contains(TEXT("글 수정")) && Get() == TEXT("쓰던답변"));

    // A new AI message arrives while the user is editing.
    Set(TEXT("고치는중"));
    Ai(TEXT("{\"reply\":\"") + Talk.AnnotationId + TEXT("\",\"frame\":2,\"text\":\"AI첫답\"}"));
    TestEqual(TEXT("The text being written stays"), Get(), FString(TEXT("고치는중")));
    TestTrue(TEXT("Conflict notice"), R19Shows(Tab, TEXT("그 사이 원래 주석이 바뀌었습니다")));
    R19Click(Tab, TEXT("답변 저장"));
    Talk = Disk(Question);
    TestTrue(TEXT("After the notice the text is added behind the AI message, not over it"), Talk.Replies.Num() == 3
        && Talk.Replies[1].Text == TEXT("AI첫답") && Talk.Replies[2].Text == TEXT("고치는중") && Talk.Replies[2].Frame == -1);
    Ai(TEXT("{\"reply\":\"") + Talk.AnnotationId + TEXT("\",\"frame\":2,\"text\":\"AI다시답\"}"));
    TestTrue(TEXT("The state says the user should check"), R19Shows(Tab, TEXT("확인해 주세요")));
    Set(TEXT("버릴글"));

    // Discard, then a draft without any range change while the AI moves the range.
    // A row shows its last message, so pick the conversation by its number.
    const FString Row = JJAnimReviewNotes::Number(Talk, Bundle.Annotations);
    R19ClickLast(Tab, TEXT("쓰던 글 버리기"));
    R19Click(Tab, Mine);
    TestTrue(TEXT("Select the conversation"), R19Click(Tab, Row));
    TestTrue(TEXT("Discarding left an empty continuation"), Get().IsEmpty() && !R19Shows(Tab, TEXT("그 사이 원래 주석이 바뀌었습니다")));
    Set(TEXT("범위안바꾼답"));
    R19Click(Tab, Mine);
    Ai(TEXT("{\"reply\":\"") + Talk.AnnotationId + TEXT("\",\"frame\":5,\"endFrame\":8,\"text\":\"AI둘째답\"}"));
    TestTrue(TEXT("Select the conversation"), R19Click(Tab, Row));
    TestEqual(TEXT("Draft restored"), Get(), FString(TEXT("범위안바꾼답")));
    R19Click(Tab, TEXT("답변 저장"));
    Talk = Disk(Question);
    if (TestTrue(TEXT("Answer saved"), Talk.Replies.Num() == 5 && Talk.Replies.Last().Text == TEXT("범위안바꾼답")))
    {
        TestEqual(TEXT("The user never changed the range, so the answer has none"), Talk.Replies.Last().Frame, -1);
        TestTrue(TEXT("The AI's range stays current"), JJAnimReviewNotes::Range(Talk) == FIntPoint(5, 8));
    }

    // Finish and reopen.
    TestTrue(TEXT("Resolve button"), R19Click(Tab, TEXT("해결")));
    TestTrue(TEXT("Finished conversations are folded"), R19Shows(Tab, TEXT("끝난 대화 1개")));
    return true;
}

#endif
