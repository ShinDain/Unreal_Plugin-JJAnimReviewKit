#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "IAnimationEditor.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "JJAnimReviewEditing.h"
#include "JJAnimReviewEngineCompat.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewNoteInput.h"
#include "JJAnimReviewNotes.h"
#include "JJAnimReviewService.h"
#include "JJAnimReviewStore.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/SecureHash.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace JJAnimReviewKitR12TestsPrivate
{
    constexpr EAutomationTestFlags R12TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

    const FString R12Content = TEXT("pose_md5_v2:00000000000000000000000000000012");
    const FString R12Fake = TEXT("/Game/ClaudeTest/Fake.Fake");
    const FString R12Idle = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Idle.Tutorial_Idle");
    const FString R12PendingHeader = TEXT("## 답을 기다리는 중 (고치지 않는다)");
    const FString R12ConfirmedHeader = TEXT("## 끝난 지시 (다시 반영하지 않는다)");

    FJJReviewBundle R12Bundle(int32 TakeNumber = 2)
    {
        FJJReviewBundle Bundle;
        Bundle.Asset = R12Fake;
        Bundle.Clip.Asset = R12Fake;
        Bundle.TakeNumber = TakeNumber;
        Bundle.Take = FString::Printf(TEXT("take_%d"), TakeNumber);
        Bundle.ContentId = R12Content;
        Bundle.CreatedUtc = TEXT("2026-12-23T00:00:00Z");
        Bundle.UpdatedUtc = Bundle.CreatedUtc;
        return Bundle;
    }

    FJJReviewAnnotation R12Note(const TCHAR* Id, const TCHAR* Author, const TCHAR* Text, int32 Frame = 12, int32 End = 20)
    {
        FJJReviewAnnotation Note;
        Note.AnnotationId = Id;
        Note.Author = Author;
        Note.Text = Text;
        Note.Frame = Frame;
        Note.EndFrame = End;
        Note.Bones = { TEXT("hand_l") };
        Note.Bone = TEXT("hand_l");
        Note.AuthoredTake = TEXT("take_2");
        Note.AuthoredContentId = R12Content;
        return Note;
    }

    const FJJReviewAnnotation* R12Find(const TArray<FJJReviewAnnotation>& Notes, const FString& Text)
    {
        return Notes.FindByPredicate([&](const FJJReviewAnnotation& Note)
        {
            return Note.Text == Text;
        });
    }

    TSharedPtr<FJsonObject> R12Parse(const FString& Json)
    {
        TSharedPtr<FJsonObject> Object;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        return Object;
    }

    FString R12Write(const TSharedPtr<FJsonObject>& Object)
    {
        FString Out;
        FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Out));
        return Out;
    }

    // The shape an older writer produced: v3 has no author/reply, v2 also has no clip/findings/differences.
    TSharedPtr<FJsonObject> R12AsOld(const FJJReviewBundle& Bundle, int32 Version)
    {
        FString Json;
        JJAnimReviewModel::ToJson(Bundle, Json);
        const TSharedPtr<FJsonObject> Object = R12Parse(Json);
        Object->SetNumberField(TEXT("schemaVersion"), Version);
        Object->SetArrayField(TEXT("poseDifferences"), {});
        for (const auto& Value : Object->GetArrayField(TEXT("annotations")))
        {
            const TSharedPtr<FJsonObject> Note = Value->AsObject();
            Note->RemoveField(TEXT("author"));
            Note->RemoveField(TEXT("replies"));
            Note->RemoveField(TEXT("poseResults"));
            Note->SetStringField(TEXT("direction"), TEXT(""));
            Note->SetStringField(TEXT("amount"), TEXT(""));
            Note->SetBoolField(TEXT("bFromPreviousVersion"), false);
        }
        // Fields added by v5: the joint standard in the profile and the v2 clip.
        Object->GetObjectField(TEXT("profileSettings"))->RemoveField(TEXT("jointStandard"));
        const TSharedPtr<FJsonObject> Clip = Object->GetObjectField(TEXT("clip"));
        Clip->RemoveField(TEXT("jointStandard"));
        Clip->SetNumberField(TEXT("schemaVersion"), 1);
        if (Version == 2)
        {
            Object->RemoveField(TEXT("clip"));
            Object->RemoveField(TEXT("findings"));
            Object->RemoveField(TEXT("takeDifferences"));
            const TSharedPtr<FJsonObject> Profile = Object->GetObjectField(TEXT("profileSettings"));
            Profile->RemoveField(TEXT("ignoredBones"));
            Profile->RemoveField(TEXT("bGroundFromClip"));
            for (const auto& Entry : Profile->GetObjectField(TEXT("checks"))->Values)
            {
                Entry.Value->AsObject()->RemoveField(TEXT("severity"));
            }
        }
        return Object;
    }

    bool R12Reads(const FString& Json, FJJReviewBundle& Bundle, FString& Error)
    {
        return JJAnimReviewModel::FromJson(Json, Bundle, Error) && JJAnimReviewModel::ValidateBundle(Bundle, Error);
    }

    FString R12NotesJson(const FString& Items)
    {
        return TEXT("{\"schemaVersion\":1,\"notes\":[") + Items + TEXT("]}");
    }

    FString R12Item(const FString& Text, int32 Frame = 1, const TCHAR* Extra = TEXT(""))
    {
        return FString::Printf(TEXT("{\"frame\":%d,\"text\":\"%s\"%s}"), Frame, *Text, Extra);
    }

    FString R12Md5(const FString& File)
    {
        return LexToString(FMD5Hash::HashFile(*File));
    }

    // Relative path -> hash of every file under Directory.
    TMap<FString, FString> R12Snapshot(const FString& Directory)
    {
        TArray<FString> Files;
        IFileManager::Get().FindFilesRecursive(Files, *Directory, TEXT("*"), true, false);
        TMap<FString, FString> Result;
        for (const FString& File : Files)
        {
            Result.Add(File, R12Md5(File));
        }
        return Result;
    }

    FString R12Text(const FString& Path)
    {
        FString Text;
        FFileHelper::LoadFileToString(Text, *Path);
        Text.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
        return Text;
    }

    void R12SaveUtf8(const FString& Text, const FString& Path)
    {
        FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }

    FString R12Directory(const FString& Output, const FString& Asset)
    {
        FString Root;
        FString Error;
        FJJAnimReviewStore::ResolveOutputRoot(Output, Root, Error);
        return Root / JJAnimReviewModel::AssetDirectoryKey(Asset);
    }

    FJJReviewNewImage R12Png(const FColor& Color)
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

    void R12Collect(const TSharedRef<SWidget>& Widget, const TCHAR* Type, TArray<TSharedRef<SWidget>>& Found)
    {
        if (Widget->GetType() == FName(Type))
        {
            Found.Add(Widget);
        }
        FChildren* Children = Widget->GetChildren();
        for (int32 Index = 0; Index < Children->Num(); ++Index)
        {
            R12Collect(Children->GetChildAt(Index), Type, Found);
        }
    }

    TArray<FString> R12ButtonLabels(const TSharedRef<SWidget>& Root, TArray<TSharedRef<SWidget>>* OutButtons = nullptr)
    {
        TArray<TSharedRef<SWidget>> Buttons;
        R12Collect(Root, TEXT("SButton"), Buttons);
        TArray<FString> Labels;
        for (const TSharedRef<SWidget>& Button : Buttons)
        {
            TArray<TSharedRef<SWidget>> Texts;
            R12Collect(Button, TEXT("STextBlock"), Texts);
            Labels.Add(Texts.IsEmpty() ? FString() : static_cast<STextBlock&>(Texts[0].Get()).GetText().ToString());
        }
        if (OutButtons)
        {
            *OutButtons = Buttons;
        }
        return Labels;
    }

    bool R12Click(const TSharedRef<SWidget>& Root, const FString& Part, bool bContains = false)
    {
        TArray<TSharedRef<SWidget>> Buttons;
        const TArray<FString> Labels = R12ButtonLabels(Root, &Buttons);
        for (int32 Index = 0; Index < Labels.Num(); ++Index)
        {
            if (bContains ? Labels[Index].Contains(Part) : Labels[Index].StartsWith(Part))
            {
                static_cast<SButton&>(Buttons[Index].Get()).SimulateClick();
                return true;
            }
        }
        return false;
    }

    // Clicks the state button of the row whose label contains Part.
    bool R12ClickState(const TSharedRef<SWidget>& Root, const FString& Part)
    {
        TArray<TSharedRef<SWidget>> Buttons;
        const TArray<FString> Labels = R12ButtonLabels(Root, &Buttons);
        for (int32 Index = 0; Index + 1 < Labels.Num(); ++Index)
        {
            if (Labels[Index].Contains(Part))
            {
                static_cast<SButton&>(Buttons[Index + 1].Get()).SimulateClick();
                return true;
            }
        }
        return false;
    }

    bool R12Shows(const TSharedRef<SWidget>& Root, const FString& Part)
    {
        TArray<TSharedRef<SWidget>> Texts;
        R12Collect(Root, TEXT("STextBlock"), Texts);
        return Texts.ContainsByPredicate([&](const TSharedRef<SWidget>& Text)
        {
            return static_cast<STextBlock&>(Text.Get()).GetText().ToString().Contains(Part);
        });
    }

    bool R12HasButton(const TSharedRef<SWidget>& Root, const FString& Label)
    {
        return R12ButtonLabels(Root).Contains(Label);
    }

    // The visible "AI 확인 요청 N개" line, or empty when it takes no space.
    FString R12CountLine(const TSharedRef<SWidget>& Root)
    {
        // Bound visibility is only refreshed by a prepass, which a headless run does not do on its own.
        Root->MarkPrepassAsDirty();
        Root->SlatePrepass(1.0f);
        TArray<TSharedRef<SWidget>> Texts;
        R12Collect(Root, TEXT("STextBlock"), Texts);
        for (const TSharedRef<SWidget>& Text : Texts)
        {
            const FString Value = static_cast<STextBlock&>(Text.Get()).GetText().ToString();
            if (Value.StartsWith(TEXT("AI 확인 요청 ")) && Value.EndsWith(TEXT("개")) && Text->GetVisibility() != EVisibility::Collapsed)
            {
                return Value;
            }
        }
        return FString();
    }
}

using namespace JJAnimReviewKitR12TestsPrivate;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR12MigrationTest, "JJAnimReviewKit.R12.Migration", R12TestFlags)

bool FJJAnimReviewR12MigrationTest::RunTest(const FString& Parameters)
{
    FJJReviewBundle Bundle = R12Bundle();
    Bundle.Annotations = { R12Note(TEXT("u"), TEXT(""), TEXT("user")) };
    FString Error;
    for (const int32 Version : { 2, 3 })
    {
        FJJReviewBundle Loaded;
        const bool bRead = R12Reads(R12Write(R12AsOld(Bundle, Version)), Loaded, Error);
        if (!TestTrue(FString::Printf(TEXT("v%d with a note reads (%s)"), Version, *Error), bRead))
        {
            continue;
        }
        TestEqual(TEXT("Becomes v6"), Loaded.SchemaVersion, 6);
        TestTrue(TEXT("User note, no reply"), Loaded.Annotations.Num() == 1 && Loaded.Annotations[0].Author.IsEmpty()
            && Loaded.Annotations[0].Replies.IsEmpty() && Loaded.Annotations[0].Text == TEXT("user"));
        for (const TCHAR* Field : { TEXT("author"), TEXT("reply") })
        {
            const TSharedPtr<FJsonObject> Old = R12AsOld(Bundle, Version);
            Old->GetArrayField(TEXT("annotations"))[0]->AsObject()->SetStringField(Field, TEXT(""));
            TestFalse(FString::Printf(TEXT("v%d already holding %s is rejected"), Version, Field), R12Reads(R12Write(Old), Loaded, Error));
        }
    }

    FJJReviewAnnotation Ai = R12Note(TEXT("a"), TEXT("ai"), TEXT("question"));
    Ai.Replies.AddDefaulted_GetRef().Text = TEXT("줄1\n줄2");
    Bundle.Annotations.Add(Ai);
    FString Json;
    JJAnimReviewModel::ToJson(Bundle, Json);
    FJJReviewBundle Loaded;
    TestTrue(FString::Printf(TEXT("v6 round trip (%s)"), *Error), R12Reads(Json, Loaded, Error));
    FString Again;
    JJAnimReviewModel::ToJson(Loaded, Again);
    TestEqual(TEXT("Round trip is stable"), Again, Json);
    TestEqual(TEXT("Written as v6"), static_cast<int32>(R12Parse(Json)->GetNumberField(TEXT("schemaVersion"))), 6);

    auto Bad = [&](const TCHAR* Label, int32 Index, TFunctionRef<void(FJsonObject&)> Change)
    {
        const TSharedPtr<FJsonObject> Object = R12Parse(Json);
        Change(*Object->GetArrayField(TEXT("annotations"))[Index]->AsObject());
        TestFalse(Label, R12Reads(R12Write(Object), Loaded, Error));
    };
    Bad(TEXT("v6 without author"), 0, [](FJsonObject& Note) { Note.RemoveField(TEXT("author")); });
    Bad(TEXT("v6 without replies"), 0, [](FJsonObject& Note) { Note.RemoveField(TEXT("replies")); });
    Bad(TEXT("Unknown author"), 1, [](FJsonObject& Note) { Note.SetStringField(TEXT("author"), TEXT("bot")); });
    Bad(TEXT("Author case"), 1, [](FJsonObject& Note) { Note.SetStringField(TEXT("author"), TEXT("AI")); });
    Bad(TEXT("User note with reply"), 0, [](FJsonObject& Note) { Note.SetStringField(TEXT("reply"), TEXT("x")); });
    Bad(TEXT("Reply of another type"), 1, [](FJsonObject& Note) { Note.SetArrayField(TEXT("reply"), {}); });
    const TSharedPtr<FJsonObject> Future = R12Parse(Json);
    Future->SetNumberField(TEXT("schemaVersion"), 7);
    TestFalse(TEXT("v7 is rejected"), R12Reads(R12Write(Future), Loaded, Error));
    return true;
}

// Optional: -JJReviewRecords=<folder holding COPIES of saved asset folders>. Never point it at the live folder.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR12RecordsTest, "JJAnimReviewKit.R12.SavedRecordMigration", R12TestFlags)

bool FJJAnimReviewR12RecordsTest::RunTest(const FString& Parameters)
{
    FString Root;
    if (!FParse::Value(FCommandLine::Get(), TEXT("JJReviewRecords="), Root))
    {
        AddInfo(TEXT("No -JJReviewRecords= folder given; nothing checked."));
        return true;
    }
    const TMap<FString, FString> Before = R12Snapshot(Root);
    TArray<FString> Files;
    IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("review.json"), true, false);
    int32 Versions[6] = {};
    int32 Notes = 0;
    int32 AsV3 = 0;
    FString Sample;
    for (const FString& File : Files)
    {
        FString Json;
        FString Error;
        FJJReviewBundle Bundle;
        FFileHelper::LoadFileToString(Json, *File);
        const TSharedPtr<FJsonObject> Object = R12Parse(Json);
        const int32 Version = Object ? static_cast<int32>(Object->GetNumberField(TEXT("schemaVersion"))) : 0;
        if (Version < 2 || Version > 5)
        {
            continue;
        }
        ++Versions[Version];
        if (!R12Reads(Json, Bundle, Error))
        {
            AddError(FString::Printf(TEXT("Unreadable v%d record %s: %s"), Version, *File, *Error));
            continue;
        }
        Notes += Bundle.Annotations.Num();
        TestTrue(TEXT("Migrated to v6, no notes invented for old records: ") + File, Bundle.SchemaVersion == 6
            && (Version >= 4 || !Bundle.Annotations.ContainsByPredicate([](const FJJReviewAnnotation& Note) { return !Note.Author.IsEmpty() || !Note.Replies.IsEmpty(); })));
        FString Written;
        FJJReviewBundle Back;
        TestTrue(TEXT("Writes v6 that reads again: ") + File, JJAnimReviewModel::ToJson(Bundle, Written) && R12Reads(Written, Back, Error)
            && static_cast<int32>(R12Parse(Written)->GetNumberField(TEXT("schemaVersion"))) == 6);
        // No v3 record exists on disk, so one is made from each v2 record. Newer records may hold values v3 cannot.
        FString Again;
        if (Version > 3)
        {
        }
        else if (R12Reads(R12Write(R12AsOld(Bundle, 3)), Back, Error) && JJAnimReviewModel::ToJson(Back, Again) && Again == Written)
        {
            ++AsV3;
        }
        else
        {
            AddError(FString::Printf(TEXT("v3 shape of %s does not read back: %s"), *File, *Error));
        }
        if (Version == 2 && (Sample.IsEmpty() || !Bundle.Annotations.IsEmpty()))
        {
            Sample = File;
        }
    }
    TestTrue(TEXT("Reading changed nothing"), R12Snapshot(Root).OrderIndependentCompareEqual(Before));
    AddInfo(FString::Printf(TEXT("review.json %d: v2 %d, v3 %d, v4 %d, v5 %d, notes %d, v3-shaped %d"),
        Files.Num(), Versions[2], Versions[3], Versions[4], Versions[5], Notes, AsV3));
    if (!TestFalse(TEXT("A v2 record exists"), Sample.IsEmpty()))
    {
        return false;
    }

    // Through the store: only the take that is saved again becomes v5.
    const FString AssetFolder = FPaths::GetPath(FPaths::GetPath(Sample));
    const FString Output = TEXT("ClaudeTests_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FString OutputRoot;
    FString Error;
    FJJAnimReviewStore::ResolveOutputRoot(Output, OutputRoot, Error);
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*OutputRoot, false, true);
    };
    FString Json;
    FFileHelper::LoadFileToString(Json, *Sample);
    const FString Asset = R12Parse(Json)->GetStringField(TEXT("asset"));
    const FString Copy = OutputRoot / JJAnimReviewModel::AssetDirectoryKey(Asset);
    TArray<FString> Sources;
    IFileManager::Get().FindFilesRecursive(Sources, *AssetFolder, TEXT("*"), true, false);
    for (const FString& Source : Sources)
    {
        FString Relative = Source;
        FPaths::MakePathRelativeTo(Relative, *(AssetFolder + TEXT("/")));
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(Copy / Relative), true);
        IFileManager::Get().Copy(*(Copy / Relative), *Source);
    }
    const TMap<FString, FString> Copied = R12Snapshot(Copy);
    FJJAnimReviewStore Store;
    TArray<FJJReviewBundle> Takes;
    FJJReviewPoseData Pose;
    if (!TestTrue(TEXT("Copied takes read: ") + Error, Store.Open(Output, Asset, Error) && Store.ReadTakes(Takes, Error) && !Takes.IsEmpty()))
    {
        return false;
    }
    for (const auto& Pair : Copied)
    {
        // The writer lock is not part of the record.
        if (!Pair.Key.EndsWith(TEXT(".writer.lock")))
        {
            TestEqual(TEXT("Reading takes rewrites nothing: ") + Pair.Key, R12Md5(Pair.Key), Pair.Value);
        }
    }
    TestTrue(TEXT("Latest take saves: ") + Error, Store.ReadPose(Takes.Last(), Pose, Error) && Store.Save(Takes.Last(), Pose, Error));
    const FString Latest = Copy / Takes.Last().Take / TEXT("review.json");
    TestEqual(TEXT("The saved take is v6"), static_cast<int32>(R12Parse(R12Text(Latest))->GetNumberField(TEXT("schemaVersion"))), 6);
    for (const auto& Pair : Copied)
    {
        if (Pair.Key.EndsWith(TEXT("review.json")) && !Pair.Key.Contains(TEXT("/") + Takes.Last().Take + TEXT("/")))
        {
            TestEqual(TEXT("Older take untouched: ") + Pair.Key, R12Md5(Pair.Key), Pair.Value);
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR12ParseTest, "JJAnimReviewKit.R12.ParseNotes", R12TestFlags)

bool FJJAnimReviewR12ParseTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewNotes;
    TArray<FJJReviewAnnotation> Notes;
    FString Error;
    const FString Good = TEXT("{\r\n \"schemaVersion\": 1,\r\n \"notes\": [\r\n  {\"frame\": 12, \"endFrame\": 20, \"bones\": [\"hand_l\"], \"text\": \"  첫 줄\\r\\n둘째 줄 \\n \"},\r\n  {\"frame\": 3, \"text\": \"b\", \"bones\": []},\r\n  {\"frame\": 4, \"text\": \"c\", \"bones\": [\"hand_l\", \"hand_r\", \"hand_l\"]}\r\n ]\r\n}");
    if (TestTrue(TEXT("Good file: ") + Error, ParseAINotes(Good, Notes, Error)) && TestEqual(TEXT("Three"), Notes.Num(), 3))
    {
        TestEqual(TEXT("CRLF and trim"), Notes[0].Text, FString(TEXT("첫 줄\n둘째 줄")));
        TestTrue(TEXT("Range and author"), Notes[0].Frame == 12 && Notes[0].EndFrame == 20 && Notes[0].Author == TEXT("ai") && Notes[0].Status == TEXT("open"));
        TestTrue(TEXT("One bone fills Bone"), Notes[0].Bone == TEXT("hand_l") && Notes[0].Bones.Num() == 1);
        TestTrue(TEXT("Empty bones"), Notes[1].Bones.IsEmpty() && Notes[1].Bone.IsNone() && EndFrame(Notes[1]) == 3);
        TestTrue(TEXT("Repeated bone collapses"), Notes[2].Bones.Num() == 2 && Notes[2].Bone.IsNone());
    }
    auto Accepts = [&](const TCHAR* Label, const FString& Json, int32 Count)
    {
        TArray<FJJReviewAnnotation> Out;
        TestTrue(FString::Printf(TEXT("%s accepted: %s"), Label, *Error), ParseAINotes(Json, Out, Error) && Out.Num() == Count);
    };
    auto Refuses = [&](const TCHAR* Label, const FString& Json, const TCHAR* Part = TEXT("Notes"))
    {
        TArray<FJJReviewAnnotation> Out = { R12Note(TEXT("keep"), TEXT("ai"), TEXT("sentinel")) };
        Error.Reset();
        TestFalse(FString::Printf(TEXT("%s is refused"), Label), ParseAINotes(Json, Out, Error));
        TestTrue(FString::Printf(TEXT("%s: output unchanged"), Label), Out.Num() == 1 && Out[0].Text == TEXT("sentinel"));
        TestTrue(FString::Printf(TEXT("%s: error names it: %s"), Label, *Error), Error.Contains(Part));
    };
    Accepts(TEXT("1 character"), R12NotesJson(R12Item(TEXT("x"))), 1);
    Accepts(TEXT("300 characters"), R12NotesJson(R12Item(TEXT("  ") + FString::ChrN(300, TEXT('가')) + TEXT("  "))), 1);
    Refuses(TEXT("301 characters"), R12NotesJson(R12Item(FString::ChrN(301, TEXT('가')))), TEXT("item 1"));
    Refuses(TEXT("Blank text"), R12NotesJson(R12Item(TEXT("  \\r\\n "))), TEXT("item 1"));
    TArray<FString> Items;
    for (int32 Index = 0; Index < 10; ++Index)
    {
        Items.Add(R12Item(TEXT("n"), Index));
    }
    Accepts(TEXT("10 items"), R12NotesJson(FString::Join(Items, TEXT(","))), 10);
    Items.Add(R12Item(TEXT("n"), 10));
    Refuses(TEXT("11 items"), R12NotesJson(FString::Join(Items, TEXT(","))));
    Refuses(TEXT("0 items"), R12NotesJson(TEXT("")));
    Refuses(TEXT("Broken JSON"), TEXT("{broken"));
    Refuses(TEXT("Version 2"), TEXT("{\"schemaVersion\":2,\"notes\":[") + R12Item(TEXT("a")) + TEXT("]}"));
    Refuses(TEXT("Version text"), TEXT("{\"schemaVersion\":\"1\",\"notes\":[") + R12Item(TEXT("a")) + TEXT("]}"));
    Refuses(TEXT("No version"), TEXT("{\"notes\":[") + R12Item(TEXT("a")) + TEXT("]}"));
    Refuses(TEXT("Unknown top field"), TEXT("{\"schemaVersion\":1,\"extra\":1,\"notes\":[") + R12Item(TEXT("a")) + TEXT("]}"));
    Refuses(TEXT("Top field case"), TEXT("{\"SchemaVersion\":1,\"notes\":[") + R12Item(TEXT("a")) + TEXT("]}"));
    Refuses(TEXT("Notes field case"), TEXT("{\"schemaVersion\":1,\"Notes\":[") + R12Item(TEXT("a")) + TEXT("]}"));
    Refuses(TEXT("Item not an object"), R12NotesJson(R12Item(TEXT("a")) + TEXT(",5")), TEXT("item 2"));
    Refuses(TEXT("Unknown item field"), R12NotesJson(R12Item(TEXT("a")) + TEXT(",") + R12Item(TEXT("b"), 2, TEXT(",\"status\":\"resolved\""))), TEXT("item 2"));
    Refuses(TEXT("Item field case"), R12NotesJson(TEXT("{\"Frame\":1,\"text\":\"a\"}")), TEXT("item 1"));
    Refuses(TEXT("endframe case"), R12NotesJson(R12Item(TEXT("a"), 1, TEXT(",\"EndFrame\":3"))), TEXT("item 1"));
    Refuses(TEXT("Both frame and Frame"), R12NotesJson(TEXT("{\"frame\":1,\"Frame\":2,\"text\":\"a\"}")), TEXT("item 1"));
    Refuses(TEXT("No frame"), R12NotesJson(TEXT("{\"text\":\"a\"}")), TEXT("item 1"));
    Refuses(TEXT("No text"), R12NotesJson(TEXT("{\"frame\":1}")), TEXT("item 1"));
    Refuses(TEXT("Number text"), R12NotesJson(TEXT("{\"frame\":1,\"text\":5}")), TEXT("item 1"));
    for (const TCHAR* Frame : { TEXT("1.5"), TEXT("-1"), TEXT("\"3\""), TEXT("1e20"), TEXT("null") })
    {
        Refuses(TEXT("Bad frame"), R12NotesJson(FString::Printf(TEXT("{\"frame\":%s,\"text\":\"a\"}"), Frame)), TEXT("item 1"));
        Refuses(TEXT("Bad endFrame"), R12NotesJson(FString::Printf(TEXT("{\"frame\":0,\"endFrame\":%s,\"text\":\"a\"}"), Frame)), TEXT("item 1"));
    }
    Refuses(TEXT("Bones not an array"), R12NotesJson(R12Item(TEXT("a"), 1, TEXT(",\"bones\":\"hand_l\""))), TEXT("item 1"));
    Refuses(TEXT("Empty bone name"), R12NotesJson(R12Item(TEXT("a"), 1, TEXT(",\"bones\":[\"\"]"))), TEXT("item 1"));
    Refuses(TEXT("None bone"), R12NotesJson(R12Item(TEXT("a"), 1, TEXT(",\"bones\":[\"None\"]"))), TEXT("item 1"));
    Refuses(TEXT("Number bone"), R12NotesJson(R12Item(TEXT("a"), 1, TEXT(",\"bones\":[1]"))), TEXT("item 1"));
    Refuses(TEXT("Same item, bones reordered"), R12NotesJson(
        R12Item(TEXT("a"), 1, TEXT(",\"bones\":[\"hand_l\",\"hand_r\"]")) + TEXT(",")
        + R12Item(TEXT(" a "), 1, TEXT(",\"endFrame\":1,\"bones\":[\"hand_r\",\"hand_l\"]"))), TEXT("item 2"));
    Accepts(TEXT("Text differing in case only is another question"), R12NotesJson(R12Item(TEXT("a")) + TEXT(",") + R12Item(TEXT("A"))), 2);

    FJJReviewPoseData Pose;
    Pose.BoneNames = { TEXT("root"), TEXT("hand_l") };
    Pose.Samples.AddDefaulted_GetRef().SourceFrame = 0;
    Pose.Samples.AddDefaulted_GetRef().SourceFrame = 30;
    const FJJReviewAnnotation Inside = R12Note(TEXT(""), TEXT("ai"), TEXT("q"), 30, INDEX_NONE);
    TestTrue(TEXT("Last frame is inside: ") + Error, ValidateAINotes({ Inside }, Pose, Error));
    for (const FJJReviewAnnotation& Outside : { R12Note(TEXT(""), TEXT("ai"), TEXT("q"), 31, INDEX_NONE),
        R12Note(TEXT(""), TEXT("ai"), TEXT("q"), 10, 31), R12Note(TEXT(""), TEXT("ai"), TEXT("q"), 10, 9) })
    {
        TestTrue(TEXT("Bad range names item 2: ") + Error, !ValidateAINotes({ Inside, Outside }, Pose, Error) && Error.Contains(TEXT("item 2")));
    }
    FJJReviewAnnotation Lost = Inside;
    Lost.Bones = { TEXT("hand_l"), TEXT("tail") };
    TestTrue(TEXT("Missing bone names item 2: ") + Error, !ValidateAINotes({ Inside, Lost }, Pose, Error)
        && Error.Contains(TEXT("item 2")) && Error.Contains(TEXT("tail")));
    TestTrue(TEXT("Nothing to check is fine"), ValidateAINotes({}, Pose, Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR12ApplyTest, "JJAnimReviewKit.R12.ApplyAndCarry", R12TestFlags)

bool FJJAnimReviewR12ApplyTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewNotes;
    FJJReviewBundle Bundle = R12Bundle(3);
    FJJReviewAnnotation User = R12Note(TEXT("user"), TEXT(""), TEXT("user"));
    FJJReviewAnnotation Keep = R12Note(TEXT("keep"), TEXT("ai"), TEXT("keep"));
    Keep.Bones = { TEXT("hand_l"), TEXT("hand_r") };
    Keep.Bone = NAME_None;
    FJJReviewAnnotation Drop = R12Note(TEXT("drop"), TEXT("ai"), TEXT("drop"));
    FJJReviewAnnotation Answered = R12Note(TEXT("answered"), TEXT("ai"), TEXT("answered"));
    Answered.Replies.AddDefaulted_GetRef().Text = TEXT("yes");
    FJJReviewAnnotation Pictured = R12Note(TEXT("pictured"), TEXT("ai"), TEXT("pictured"));
    Pictured.Replies.AddDefaulted_GetRef().Images = { TEXT("notes/a/b.png") };
    FJJReviewAnnotation Done = R12Note(TEXT("done"), TEXT("ai"), TEXT("done"));
    Done.Status = TEXT("resolved");
    Bundle.Annotations = { User, Keep, Drop, Answered, Pictured, Done };
    TestTrue(TEXT("Pending rule"), Turn(Keep) == EJJReviewTurn::User && Turn(User) != EJJReviewTurn::User
        && Turn(Answered) != EJJReviewTurn::User && Turn(Pictured) != EJJReviewTurn::User && Turn(Done) != EJJReviewTurn::User);

    auto Request = [](const TCHAR* Text)
    {
        FJJReviewAnnotation Note = R12Note(TEXT(""), TEXT("ai"), Text);
        Note.AuthoredTake.Reset();
        Note.AuthoredContentId.Reset();
        return Note;
    };
    FJJReviewAnnotation SameKeep = Request(TEXT("keep"));
    SameKeep.Bones = { TEXT("hand_r"), TEXT("hand_l") };
    SameKeep.Bone = NAME_None;
    const TArray<FJJReviewAnnotation> List = { SameKeep, Request(TEXT("answered")), Request(TEXT("done")), Request(TEXT("new")) };
    ApplyAINotes(Bundle, List);
    TArray<FString> Texts;
    for (const auto& Note : Bundle.Annotations)
    {
        Texts.Add(Note.Text);
    }
    TestEqual(TEXT("Only the unlisted pending one goes, one is added"), FString::Join(Texts, TEXT(",")), FString(TEXT("user,keep,answered,pictured,done,new")));
    TestEqual(TEXT("Same question keeps its ID"), R12Find(Bundle.Annotations, TEXT("keep"))->AnnotationId, FString(TEXT("keep")));
    TestEqual(TEXT("Answered keeps its reply"), JJAnimReviewEditing::EditableMessage(*R12Find(Bundle.Annotations, TEXT("answered"))).Text, FString(TEXT("yes")));
    TestEqual(TEXT("Confirmed is not asked again"), R12Find(Bundle.Annotations, TEXT("done"))->Status, FString(TEXT("resolved")));
    const FJJReviewAnnotation* Added = R12Find(Bundle.Annotations, TEXT("new"));
    FGuid Id;
    TestTrue(TEXT("New item: id, origin, status"), Added && FGuid::ParseExact(Added->AnnotationId, EGuidFormats::Digits, Id)
        && Added->AuthoredTake == TEXT("take_3") && Added->AuthoredContentId == R12Content && Added->Status == TEXT("open") && Added->Author == TEXT("ai"));
    Bundle.Warnings.Reset();
    ApplyAINotes(Bundle, List);
    FString Once;
    JJAnimReviewModel::ToJson(Bundle, Once);
    Bundle.Warnings.Reset();
    ApplyAINotes(Bundle, List);
    FString Twice;
    JJAnimReviewModel::ToJson(Bundle, Twice);
    TestEqual(TEXT("Applying again changes nothing"), Twice, Once);
    FString Error;
    TestTrue(TEXT("Result validates: ") + Error, JJAnimReviewModel::ValidateBundle(Bundle, Error));

    FJJReviewBundle Next = R12Bundle(0);
    Next.ContentId = TEXT("pose_md5_v2:00000000000000000000000000000013");
    JJAnimReviewModel::SelectTake(Next, &Bundle, TEXT("2026-12-23T01:00:00Z"));
    TestTrue(TEXT("Pending and answered carry"), R12Find(Next.Annotations, TEXT("keep")) && R12Find(Next.Annotations, TEXT("new"))
        && R12Find(Next.Annotations, TEXT("answered")) && R12Find(Next.Annotations, TEXT("pictured")));
    TestFalse(TEXT("Confirmed does not carry"), R12Find(Next.Annotations, TEXT("done")) != nullptr);

    ApplyAINotes(Bundle, {});
    Texts.Reset();
    for (const auto& Note : Bundle.Annotations)
    {
        Texts.Add(Note.Text);
    }
    TestEqual(TEXT("none drops pending only"), FString::Join(Texts, TEXT(",")), FString(TEXT("user,answered,pictured,done")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR12ReplyTest, "JJAnimReviewKit.R12.Reply", R12TestFlags)

bool FJJAnimReviewR12ReplyTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewEditing;
    FString Error;
    FJJReviewBundle Bundle = R12Bundle(3);
    FJJReviewAnnotation Ai = R12Note(TEXT("a"), TEXT("ai"), TEXT("question"), 500000, 500010);
    Ai.AuthoredTake = TEXT("take_1");
    Bundle.Annotations = { Ai, R12Note(TEXT("u"), TEXT(""), TEXT("user")) };

    auto Reply = [&](const TCHAR* Text, const TArray<FString>& Images)
    {
        FJJReviewAnnotation Input = Bundle.Annotations[0];
        Input.Text = Text;
        Input.Frame = INDEX_NONE;
        Input.EndFrame = INDEX_NONE;
        Input.Images = Images;
        return Apply(Bundle, Input, TEXT("reply"), Error);
    };
    auto State = [&](const TCHAR* Label, const TCHAR* Status, bool bPending)
    {
        const FJJReviewAnnotation& Note = Bundle.Annotations[0];
        TestEqual(FString::Printf(TEXT("%s: status"), Label), Note.Status, FString(Status));
        TestEqual(FString::Printf(TEXT("%s: pending"), Label), JJAnimReviewNotes::Turn(Note) == EJJReviewTurn::User, bPending);
    };
    auto Confirm = [&]()
    {
        Apply(Bundle, Bundle.Annotations[0], TEXT("resolve"), Error);
    };
    const TArray<FString> Two = { TEXT("notes/a/1.png"), TEXT("notes/a/2.png") };
    const TArray<FString> One = { TEXT("notes/a/1.png") };

    TestTrue(TEXT("A range past the clip can be answered: ") + Error, Reply(TEXT("고쳐 주세요"), {}));
    State(TEXT("answered"), TEXT("open"), false);
    Confirm();
    Reply(TEXT("고쳐 주세요"), {});
    State(TEXT("unchanged keeps confirmed"), TEXT("resolved"), false);
    Reply(TEXT("다르게"), {});
    State(TEXT("changed text reopens"), TEXT("open"), false);
    Reply(TEXT("Abc"), {});
    Confirm();
    Reply(TEXT("abc"), {});
    State(TEXT("case-only change reopens"), TEXT("open"), false);
    Confirm();
    Reply(TEXT("abc"), Two);
    State(TEXT("added image reopens"), TEXT("open"), false);
    Confirm();
    Reply(TEXT("abc"), One);
    State(TEXT("detach only keeps confirmed"), TEXT("resolved"), false);
    Apply(Bundle, Bundle.Annotations[0], TEXT("reopen"), Error);
    Reply(TEXT(""), One);
    State(TEXT("image alone is an answer"), TEXT("open"), false);
    Reply(TEXT(""), {});
    State(TEXT("nothing left is pending again"), TEXT("open"), true);
    Confirm();
    Reply(TEXT(""), {});
    State(TEXT("empty unchanged keeps confirmed"), TEXT("resolved"), false);

    FJJReviewAnnotation Other = Bundle.Annotations[0];
    Other.Text = TEXT("changed");
    Other.Frame = 1;
    Other.EndFrame = 2;
    Other.Bones = { TEXT("foot_l") };
    Other.Author.Reset();
    Other.AuthoredTake = TEXT("take_9");
    Other.Text = TEXT("ok");
    TestTrue(TEXT("Reply: ") + Error, Apply(Bundle, Other, TEXT("reply"), Error));
    const FJJReviewAnnotation& Note = Bundle.Annotations[0];
    TestTrue(TEXT("Question, range, bones and origin stay"), Note.AnnotationId == TEXT("a") && Note.Text == TEXT("question")
        && Note.Frame == 500000 && Note.EndFrame == 500010 && Note.Bones == TArray<FName>{ TEXT("hand_l") } && Note.Author == TEXT("ai")
        && Note.AuthoredTake == TEXT("take_1") && Note.AuthoredContentId == R12Content);

    FJJReviewAnnotation User = Bundle.Annotations[1];
    User.Text = TEXT("x");
    TestFalse(TEXT("A user note takes no reply"), Apply(Bundle, User, TEXT("reply"), Error));
    TestTrue(TEXT("...and is unchanged"), Bundle.Annotations[1].Replies.IsEmpty());
    TestFalse(TEXT("An AI note cannot be updated"), Apply(Bundle, Bundle.Annotations[0], TEXT("update"), Error));
    TestTrue(TEXT("resolve"), Apply(Bundle, Note, TEXT("resolve"), Error) && Bundle.Annotations[0].Status == TEXT("resolved"));
    TestTrue(TEXT("reopen"), Apply(Bundle, Bundle.Annotations[0], TEXT("reopen"), Error) && Bundle.Annotations[0].Status == TEXT("open"));
    TestTrue(TEXT("delete"), Apply(Bundle, Bundle.Annotations[0], TEXT("delete"), Error) && Bundle.Annotations.Num() == 1);
    TestFalse(TEXT("A removed note cannot be answered"), Apply(Bundle, Other, TEXT("reply"), Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR12MarkdownTest, "JJAnimReviewKit.R12.Markdown", R12TestFlags)

bool FJJAnimReviewR12MarkdownTest::RunTest(const FString& Parameters)
{
    FJJReviewBundle Base = R12Bundle(2);
    Base.Warnings = { TEXT("base warning") };
    FJJReviewAnnotation User = R12Note(TEXT("u"), TEXT(""), TEXT("사용자 지적"));
    Base.Annotations = { User };
    const FString Without = JJAnimReviewModel::MakeMarkdown(Base);
    TestTrue(TEXT("No AI headers without AI notes"), !Without.Contains(R12PendingHeader) && !Without.Contains(R12ConfirmedHeader));

    FJJReviewBundle Full = Base;
    FJJReviewAnnotation Pending = R12Note(TEXT("p"), TEXT("ai"), TEXT("질문 첫 줄\n둘째 줄"));
    FJJReviewAnnotation Confirmed = R12Note(TEXT("c"), TEXT("ai"), TEXT("확인한 질문"), 5, INDEX_NONE);
    Confirmed.Status = TEXT("resolved");
    Confirmed.Replies.AddDefaulted_GetRef().Text = TEXT("좋아요");
    Full.Annotations.Add(Pending);
    Full.Annotations.Add(Confirmed);
    const FString With = JJAnimReviewModel::MakeMarkdown(Full);
    const FString Sections = R12PendingHeader + TEXT("\n- #P 12–20f [hand_l]\n  - AI(take_2): 질문 첫 줄\n    둘째 줄\n")
        + R12ConfirmedHeader + TEXT("\n- #C 5f [hand_l]\n  - 사용자: 좋아요\n");
    TestTrue(TEXT("Pending and confirmed sections:\n") + With, With.Contains(Sections));
    TestEqual(TEXT("Everything else is byte-identical to the output without AI notes"), With.Replace(*Sections, TEXT(""), ESearchCase::CaseSensitive), Without);
    TestTrue(TEXT("Sections come before warnings"), With.Find(R12PendingHeader) < With.Find(TEXT("- WARNING: base warning")));

    FJJReviewBundle Answers = R12Bundle(2);
    FJJReviewAnnotation Now = R12Note(TEXT("a"), TEXT("ai"), TEXT("Q"));
    Now.Replies.AddDefaulted_GetRef().Text = TEXT("A1\r\nA2\nA3");
    FJJReviewAnnotation Old = R12Note(TEXT("b"), TEXT("ai"), TEXT("Old"));
    Old.AuthoredTake = TEXT("take_1");
    Old.Replies.AddDefaulted_GetRef().Images = { TEXT("notes/b/1.png") };
    FJJReviewAnnotation OldPending = R12Note(TEXT("c"), TEXT("ai"), TEXT("OldAsk"), 25, 28);
    OldPending.AuthoredTake = TEXT("take_1");
    Answers.Annotations = { Now, Old, OldPending };
    FJJReviewSummaryContext Context;
    Context.LastFrames.Add(TEXT("take_1"), 30);
    Context.LastFrames.Add(TEXT("take_2"), 20);
    const FString Markdown = JJAnimReviewModel::MakeMarkdown(Answers, FString(), Context);
    const FString Label = TEXT("[take_1에서 작성, 그때 0–30f, 지금 0–20f]");
    TestTrue(TEXT("Answered is an instruction with its lines:\n") + Markdown,
        Markdown.Contains(TEXT("## 사용자 지시 (고칠 것)\n- #A 12–20f [hand_l]\n  - AI(take_2): Q\n  - 사용자: A1\n    A2\n    A3\n")));
    TestTrue(TEXT("Carried image answer keeps its take label and picture"), Markdown.Contains(TEXT("- #B 12–20f [hand_l] ")
        + Label + TEXT("\n  - AI(take_1): Old\n  - 사용자: \n    image (asset directory): notes/b/1.png\n")));
    TestTrue(TEXT("Carried pending keeps the take label"), Markdown.Contains(R12PendingHeader + TEXT("\n- #C 25–28f [hand_l] ") + Label));
    TestFalse(TEXT("No confirmed header"), Markdown.Contains(R12ConfirmedHeader));
    TestEqual(TEXT("Each question once"), Markdown.Find(TEXT("): Q\n")), Markdown.Find(TEXT("): Q\n"), ESearchCase::CaseSensitive, ESearchDir::FromEnd));

    FJJReviewBundle Big = R12Bundle(2);
    for (int32 Index = 0; Index < 10; ++Index)
    {
        Big.Annotations.Add(R12Note(*FString::Printf(TEXT("n%d"), Index), TEXT("ai"),
            *(FString::ChrN(280, TEXT('가')) + FString::Printf(TEXT("끝%d"), Index)), Index, INDEX_NONE));
    }
    const FString Cut = JJAnimReviewModel::MakeMarkdown(Big);
    int32 Shown = 0;
    for (int32 Index = 0; Index < 10; ++Index)
    {
        Shown += Cut.Contains(FString::Printf(TEXT("끝%d"), Index)) ? 1 : 0;
    }
    TestTrue(TEXT("Budget kept"), FTCHARToUTF8(*Cut).Length() <= 6000);
    TestTrue(TEXT("Some are shown, some omitted"), Shown > 0 && Shown < 10);
    TestTrue(TEXT("Omitted ones are counted as notes:\n") + Cut, Cut.Contains(FString::Printf(TEXT("notes=%d differences=0 other=0."), 10 - Shown)));

    // A long answer has no length limit; the summary drops the whole line (same rule as a long user note).
    FJJReviewBundle Long = R12Bundle(2);
    FJJReviewAnnotation Essay = R12Note(TEXT("e"), TEXT("ai"), TEXT("Q"));
    Essay.Replies.AddDefaulted_GetRef().Text = FString::ChrN(2000, TEXT('가'));
    Long.Annotations = { Essay };
    const FString Dropped = JJAnimReviewModel::MakeMarkdown(Long);
    AddInfo(FString::Printf(TEXT("R12 2000-character Korean reply: in summary %d, omitted notes=1 %d"),
        Dropped.Contains(TEXT("가가가")) ? 1 : 0, Dropped.Contains(TEXT("notes=1")) ? 1 : 0));
    Essay.Replies.Last().Text = FString::ChrN(1500, TEXT('a')) + TEXT("END");
    Long.Annotations = { Essay };
    TestTrue(TEXT("A long answer within budget is not cut"), JJAnimReviewModel::MakeMarkdown(Long).Contains(TEXT("aEND")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR12RunTest, "JJAnimReviewKit.R12.ServiceRun", R12TestFlags)

bool FJJAnimReviewR12RunTest::RunTest(const FString& Parameters)
{
    const FString Output = TEXT("ClaudeTests_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FString OutputRoot;
    FString Error;
    FJJAnimReviewStore::ResolveOutputRoot(Output, OutputRoot, Error);
    const FString Directory = R12Directory(Output, R12Idle);
    const FString NotesFile = OutputRoot / TEXT("my notes/review notes.json");
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*OutputRoot, false, true);
    };
    FJJAnimReviewRequest Request;
    Request.Asset = R12Idle;
    Request.Output = Output;
    FJJReviewBundle Bundle;
    FJJAnimReviewResponse Response;
    auto Run = [&](const TOptional<FString>& Notes)
    {
        Request.Notes = Notes;
        Response = JJAnimReviewService::Run(Request);
        FJJAnimReviewStore Store;
        TArray<FJJReviewBundle> Takes;
        if (Store.OpenReadOnly(Output, R12Idle, Error) && Store.ReadTakes(Takes, Error) && !Takes.IsEmpty())
        {
            Bundle = Takes.Last();
        }
        return Response.ExitCode;
    };

    // A refused list on a fresh output creates nothing.
    R12SaveUtf8(R12NotesJson(TEXT("{\"frame\":100000,\"text\":\"밖\"}")), NotesFile);
    TestEqual(TEXT("Outside the clip is an execution error"), Run(NotesFile), 2);
    TestTrue(TEXT("Error names the item: ") + Response.Error, Response.Error.Contains(TEXT("item 1")));
    TestFalse(TEXT("No bundle folder is created"), IFileManager::Get().DirectoryExists(*Directory));

    const int32 PlainExit = Run({});
    if (!TestTrue(TEXT("Plain run works: ") + Response.Error, PlainExit != 2))
    {
        return false;
    }
    const FString PlainStatus = Bundle.CheckStatus;
    const FString PlainSummary = R12Text(Directory / Bundle.Take / TEXT("review.md"));

    const FString Question = TEXT("버튼에 손이 닿게 하려고 상체를 더 숙였습니다.\\r\\n괜찮은지 봐 주세요.");
    R12SaveUtf8(R12NotesJson(TEXT("{\"frame\":0,\"endFrame\":5,\"bones\":[\"hand_l\"],\"text\":\"") + Question + TEXT("\"},{\"frame\":3,\"text\":\"둘째\"}")), NotesFile);
    const FString NotesHash = R12Md5(NotesFile);
    TestEqual(TEXT("Notes do not change the exit code"), Run(NotesFile), PlainExit);
    TestEqual(TEXT("Notes do not change the check status"), Bundle.CheckStatus, PlainStatus);
    TestEqual(TEXT("Two saved: ") + Response.Error, Bundle.Annotations.Num(), 2);
    TestEqual(TEXT("Notes file is left alone"), R12Md5(NotesFile), NotesHash);
    const FString Summary = R12Text(Directory / Bundle.Take / TEXT("review.md"));
    TestTrue(TEXT("Summary asks:\n") + Summary, Summary.Contains(R12PendingHeader) && Summary.Contains(TEXT("상체를 더 숙였습니다.\n    괜찮은지")));
    TArray<FString> Ids;
    for (const auto& Note : Bundle.Annotations)
    {
        Ids.Add(Note.AnnotationId);
    }

    FString Relative = NotesFile;
    FPaths::MakePathRelativeTo(Relative, *FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
    Run(Relative);
    TestTrue(TEXT("Same list by a project-relative path adds nothing: ") + Response.Error,
        Response.ExitCode == PlainExit && Bundle.Annotations.Num() == 2 && Bundle.Annotations[0].AnnotationId == Ids[0] && Bundle.Annotations[1].AnnotationId == Ids[1]);
    Run({});
    TestTrue(TEXT("Omitting -Notes keeps them"), Bundle.Annotations.Num() == 2);

    // Refused inputs leave every file as it was, even with a clip-changing argument.
    const TMap<FString, FString> Before = R12Snapshot(Directory);
    TestTrue(TEXT("There is something to compare"), Before.Num() > 2);
    const FString Bad[] =
    {
        TEXT("{broken"),
        R12NotesJson(R12Item(TEXT("a"), 0, TEXT(",\"bones\":[\"no_such_bone\"]"))),
        R12NotesJson(R12Item(TEXT("a"), 100000)),
        R12NotesJson(R12Item(TEXT("a")) + TEXT(",") + R12Item(TEXT("a"))),
        R12NotesJson(TEXT("{\"frame\":0,\"text\":\"a\",\"reply\":\"b\"}"))
    };
    Request.Loop = TEXT("loop");
    Request.Skip = TEXT("pop:reason");
    const FString BadFile = OutputRoot / TEXT("bad.json");
    for (const FString& Json : Bad)
    {
        R12SaveUtf8(Json, BadFile);
        TestEqual(TEXT("Refused: ") + Json, Run(BadFile), 2);
        TestTrue(TEXT("Nothing changed: ") + Json, R12Snapshot(Directory).OrderIndependentCompareEqual(Before));
    }
    TestEqual(TEXT("A missing file is an execution error"), Run(OutputRoot / TEXT("nothing.json")), 2);
    TestEqual(TEXT("An empty path is an execution error"), Run(FString()), 2);
    TestTrue(TEXT("Still nothing changed"), R12Snapshot(Directory).OrderIndependentCompareEqual(Before));
    Request.Loop.Reset();
    Request.Skip.Reset();

    // Carried notes beyond a shorter clip: only the user's is warned about.
    {
        FJJAnimReviewStore Store;
        TArray<FJJReviewBundle> Takes;
        FJJReviewPoseData Pose;
        if (!TestTrue(TEXT("Take opens: ") + Error, Store.Open(Output, R12Idle, Error) && Store.ReadTakes(Takes, Error) && Store.ReadPose(Takes.Last(), Pose, Error)))
        {
            return false;
        }
        FJJReviewBundle Changed = Takes.Last();
        FJJReviewAnnotation User = Changed.Annotations[0];
        User.AnnotationId = TEXT("userbeyond");
        User.Author.Reset();
        User.Frame = User.EndFrame = 100000;
        FJJReviewAnnotation Ai = Changed.Annotations[0];
        Ai.AnnotationId = TEXT("aibeyond");
        Ai.Replies.AddDefaulted_GetRef().Text = TEXT("reply");
        Ai.Frame = Ai.EndFrame = 100000;
        FJJReviewAnnotation Asked = Changed.Annotations[0];
        Asked.AnnotationId = TEXT("zzaskedbeyond");
        Asked.Frame = Asked.EndFrame = 100000;
        Changed.Annotations.Add(User);
        Changed.Annotations.Add(Ai);
        Changed.Annotations.Add(Asked);
        TestTrue(TEXT("Saved: ") + Error, Store.Save(Changed, Pose, Error));
    }
    Run({});
    const FString Warnings = FString::Join(Bundle.Warnings, TEXT("\n"));
    TestTrue(TEXT("User note is warned: ") + Warnings, Warnings.Contains(TEXT("adjust its range: #USERBE")));
    TestTrue(TEXT("An answered AI question waits for the AI, so it is warned"), Warnings.Contains(TEXT("adjust its range: #AIBEYO")));
    TestFalse(TEXT("A question waiting for the user is not warned"), Warnings.Contains(TEXT("#ZZASKE")));
    Run(FString(TEXT("none")));
    TestTrue(TEXT("none deletes pending only"), Bundle.Annotations.Num() == 2
        && !Bundle.Annotations.ContainsByPredicate([&](const FJJReviewAnnotation& Note) { return Note.AnnotationId == Ids[0] || Note.AnnotationId == Ids[1]; }));

    // A montage takes no notes.
    const TStrongObjectPtr<UAnimSequence> Idle(JJAnimReviewEngineCompat::LoadAnimation(R12Idle, Error));
    if (TestTrue(TEXT("Clip loads"), Idle.IsValid()))
    {
        const FString Name = TEXT("AM_R12_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
        UPackage* Package = CreatePackage(*(TEXT("/Game/ClaudeTests/") + Name));
        const TStrongObjectPtr<UAnimMontage> Montage(NewObject<UAnimMontage>(Package, *Name, RF_Public | RF_Standalone | RF_Transient));
        Montage->SetSkeleton(Idle->GetSkeleton());
        for (const TCHAR* Value : { TEXT("none"), TEXT("x.json") })
        {
            FJJAnimReviewRequest Refused;
            Refused.Asset = Montage->GetPathName();
            Refused.Output = Output;
            Refused.Notes = Value;
            const FJJAnimReviewResponse Answer = JJAnimReviewService::Run(Refused);
            TestTrue(TEXT("Montage with -Notes is refused: ") + Answer.Error, Answer.ExitCode == 2 && Answer.Error.Contains(TEXT("-Notes")));
        }
        TestFalse(TEXT("No montage folder"), IFileManager::Get().DirectoryExists(*R12Directory(Output, Montage->GetPathName())));
        Montage->ClearFlags(RF_Public | RF_Standalone);
        Package->SetDirtyFlag(false);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR12ImagesTest, "JJAnimReviewKit.R12.ReplyImages", R12TestFlags)

bool FJJAnimReviewR12ImagesTest::RunTest(const FString& Parameters)
{
    const FString Directory = R12Directory(TEXT(""), R12Idle);
    if (IFileManager::Get().DirectoryExists(*Directory))
    {
        AddError(TEXT("A real review folder exists for the engine test clip; refusing to touch it."));
        return false;
    }
    const FString Temp = TEXT("ClaudeTests_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FString TempRoot;
    FString Error;
    FJJAnimReviewStore::ResolveOutputRoot(Temp, TempRoot, Error);
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Directory, false, true);
        IFileManager::Get().DeleteDirectory(*TempRoot, false, true);
    };
    FJJAnimReviewRequest Request;
    Request.Asset = R12Idle;
    Request.Notes = TempRoot / TEXT("notes.json");
    R12SaveUtf8(R12NotesJson(R12Item(TEXT("질문"), 0)), Request.Notes.GetValue());
    const FJJAnimReviewResponse First = JJAnimReviewService::Run(Request);
    if (!TestTrue(TEXT("Run: ") + First.Error, IFileManager::Get().DirectoryExists(*Directory)))
    {
        return false;
    }
    FJJReviewBundle Bundle;
    TArray<FJJReviewBundle> Takes;
    auto Read = [&]()
    {
        JJAnimReviewService::ReadLatest(R12Idle, Bundle, Takes, Error);
        return Bundle.Annotations[0];
    };
    // A reply takes the message being written, not the whole conversation.
    auto Input = [](const FJJReviewAnnotation& Source)
    {
        FJJReviewAnnotation Result = Source;
        const FJJReviewReply Message = JJAnimReviewEditing::EditableMessage(Source);
        Result.Text = Message.Text;
        Result.Images = Message.Images;
        Result.Frame = Result.EndFrame = INDEX_NONE;
        return Result;
    };
    auto Pictures = [](const FJJReviewAnnotation& Source)
    {
        return JJAnimReviewEditing::EditableMessage(Source).Images;
    };
    FJJReviewAnnotation Note = Read();
    TestTrue(TEXT("Image-only answer saves: ") + Error, JJAnimReviewService::EditAnnotationWithImages(R12Idle, Bundle.ContentId,
        Input(Note), TEXT("reply"), { R12Png(FColor::Red), R12Png(FColor::Blue) }, Error));
    Note = Read();
    TestTrue(TEXT("Two images, answered"), Pictures(Note).Num() == 2 && Note.Status == TEXT("open") && JJAnimReviewNotes::Turn(Note) != EJJReviewTurn::User
        && IFileManager::Get().FileExists(*(Directory / Pictures(Note)[0])));
    TestTrue(TEXT("Summary says look at the image"), R12Text(Directory / Bundle.Take / TEXT("review.md")).Contains(TEXT("image (asset directory): notes/")));
    JJAnimReviewService::EditAnnotation(R12Idle, Bundle.ContentId, Note, TEXT("resolve"), Error);
    Note = Read();
    FJJReviewAnnotation Detached = Input(Note);
    Detached.Images.RemoveAt(1);
    TestTrue(TEXT("Detach saves: ") + Error, JJAnimReviewService::EditAnnotation(R12Idle, Bundle.ContentId, Detached, TEXT("reply"), Error));
    Note = Read();
    TestTrue(TEXT("Detach keeps confirmed"), Pictures(Note).Num() == 1 && Note.Status == TEXT("resolved"));
    TestTrue(TEXT("Image added to confirmed: ") + Error, JJAnimReviewService::EditAnnotationWithImages(R12Idle, Bundle.ContentId,
        Input(Note), TEXT("reply"), { R12Png(FColor::Green) }, Error));
    Note = Read();
    TestTrue(TEXT("...reopens it"), Pictures(Note).Num() == 2 && Note.Status == TEXT("open"));

    FJJReviewAnnotation User;
    User.Text = TEXT("user");
    TestTrue(TEXT("User note: ") + Error, JJAnimReviewService::EditAnnotation(R12Idle, Bundle.ContentId, User, TEXT("add"), Error));
    Read();
    const int32 Files = R12Snapshot(Directory / TEXT("notes")).Num();
    TestFalse(TEXT("A user note takes no image reply"), JJAnimReviewService::EditAnnotationWithImages(R12Idle, Bundle.ContentId,
        Bundle.Annotations[1], TEXT("reply"), { R12Png(FColor::White) }, Error));
    TestEqual(TEXT("No image is left behind"), R12Snapshot(Directory / TEXT("notes")).Num(), Files);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR12TabTest, "JJAnimReviewKit.R12.Tab", R12TestFlags)

bool FJJAnimReviewR12TabTest::RunTest(const FString& Parameters)
{
    const FString Directory = R12Directory(TEXT(""), R12Idle);
    if (IFileManager::Get().DirectoryExists(*Directory))
    {
        AddError(TEXT("A real review folder exists for the engine test clip; refusing to touch it."));
        return false;
    }
    FString Error;
    const TStrongObjectPtr<UAnimSequence> Idle(JJAnimReviewEngineCompat::LoadAnimation(R12Idle, Error));
    auto* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
    if (!TestTrue(TEXT("Clip and editor are available"), Idle.IsValid() && Subsystem))
    {
        return false;
    }
    const FString Temp = TEXT("ClaudeTests_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FString TempRoot;
    FJJAnimReviewStore::ResolveOutputRoot(Temp, TempRoot, Error);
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
    R12Collect(Tab, TEXT("SJJAnimReviewNoteInput"), Inputs);
    if (!TestEqual(TEXT("Direction input and note input"), Inputs.Num(), 2))
    {
        return false;
    }
    SJJAnimReviewNoteInput& Input = static_cast<SJJAnimReviewNoteInput&>(Inputs[1].Get());
    auto Set = [&](const TCHAR* Text)
    {
        Input.SetText(FText::FromString(Text));
    };
    auto Get = [&]()
    {
        return Input.GetText().ToString();
    };
    FJJReviewBundle Bundle;
    TArray<FJJReviewBundle> Takes;
    auto Disk = [&](const FString& Text)
    {
        JJAnimReviewService::ReadLatest(R12Idle, Bundle, Takes, Error);
        const FJJReviewAnnotation* Found = R12Find(Bundle.Annotations, Text);
        return Found ? *Found : FJJReviewAnnotation();
    };
    auto Count = [&]()
    {
        JJAnimReviewService::ReadLatest(R12Idle, Bundle, Takes, Error);
        return Bundle.Annotations.Num();
    };
    FJJAnimReviewRequest Request;
    Request.Asset = R12Idle;
    auto Ask = [&](const FString& Items)
    {
        Request.Notes = TempRoot / TEXT("notes.json");
        R12SaveUtf8(R12NotesJson(Items), Request.Notes.GetValue());
        TestTrue(TEXT("Ask: ") + JJAnimReviewService::Run(Request).Error, Count() >= 0);
    };
    const FString A = TEXT("손이 버튼에 닿게 하려고 상체를 조금 더 숙였습니다. 너무 구부정해 보이지 않는지 봐 주세요.");
    const FString B = TEXT("발을 떼는 순간을 두 프레임 늦췄습니다. 타이밍이 어색하지 않은지 봐 주세요.");
    const FString C = TEXT("고개를 먼저 돌리게 했습니다. 의도한 느낌인지 봐 주세요.");

    auto Look = [&](const TCHAR* Label, const FVector2D& Size)
    {
        if (!FApp::CanEverRender())
        {
            return;
        }
        Dock->SetContent(SNullWidget::NullWidget);
        const TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(Size).SizingRule(ESizingRule::FixedSize).AutoCenter(EAutoCenter::None).ScreenPosition(FVector2D(10, 10))
        [
            Tab
        ];
        FSlateApplication::Get().AddWindow(Window, true);
        auto Tick = []()
        {
            for (int32 Index = 0; Index < 3; ++Index)
            {
                FSlateApplication::Get().Tick();
            }
        };
        auto Shot = [&](const TCHAR* Part)
        {
            TArray<FColor> Pixels;
            FIntVector Extent;
            if (FSlateApplication::Get().TakeScreenshot(Window, Pixels, Extent))
            {
                for (FColor& Pixel : Pixels)
                {
                    Pixel.A = 255;
                }
                const FString Picture = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()
                    / FString::Printf(TEXT("JJAnimReview/ClaudeR12_%s_%d_%s.png"), Label, int32(Size.Y), Part));
                if (FImageUtils::SaveImageByExtension(*Picture, FImageView(Pixels.GetData(), Extent.X, Extent.Y)))
                {
                    AddInfo(TEXT("R12PNG ") + Picture);
                }
            }
        };
        Tick();
        TArray<TSharedRef<SWidget>> Lists;
        R12Collect(Tab, TEXT("SScrollBox"), Lists);
        TSharedPtr<SWidget> List;
        for (const TSharedRef<SWidget>& Item : Lists)
        {
            if (R12Shows(Item, TEXT("[AI 확인 요청]")))
            {
                List = Item;
            }
        }
        SScrollBox& Outer = static_cast<SScrollBox&>(Lists[0].Get());
        Shot(TEXT("top"));
        if (List.IsValid() && List != Lists[0])
        {
            const double Height = List->GetTickSpaceGeometry().GetLocalSize().Y;
            TestTrue(FString::Printf(TEXT("Window %.0f: the note list stays usable: %.0f"), Size.Y, Height), Height >= 159);
            Outer.ScrollDescendantIntoView(List, false, EDescendantScrollDestination::TopOrLeft);
            Tick();
            Shot(TEXT("list"));
        }
        Outer.ScrollToEnd();
        Tick();
        Shot(TEXT("end"));
        Outer.ScrollToStart();
        Tick();
        Window->SetContent(SNullWidget::NullWidget);
        FSlateApplication::Get().DestroyWindowImmediately(Window);
        Dock->SetContent(Tab);
    };

    // A user note first, so the pending rows have something to jump over.
    JJAnimReviewService::Run(Request);
    R12Click(Tab, TEXT("새로고침"));
    Set(TEXT("사용자 주석"));
    R12Click(Tab, TEXT("현재 위치에 추가"));
    TestTrue(TEXT("No count line without AI requests"), R12CountLine(Tab).IsEmpty());
    Ask(R12Item(A, 0) + TEXT(",") + R12Item(B, 1) + TEXT(",") + R12Item(C, 2));
    R12Click(Tab, TEXT("새로고침"));
    TestEqual(TEXT("Count line"), R12CountLine(Tab), FString(TEXT("AI 확인 요청 3개")));
    TArray<FString> Rows;
    for (const FString& Label : R12ButtonLabels(Tab))
    {
        if (Label.Contains(TEXT("#")) && Label.Contains(TEXT(" · ")))
        {
            Rows.Add(Label);
        }
    }
    TestTrue(TEXT("Pending rows first, user row last: ") + FString::Join(Rows, TEXT(" | ")), Rows.Num() == 4
        && Rows[0].Contains(TEXT("확인해 주세요")) && Rows[0].Contains(A) && Rows[1].Contains(B) && Rows[2].Contains(C)
        && Rows[3].Contains(TEXT("사용자 주석")) && Rows[3].Contains(TEXT("AI가 고칠 차례")));
    Count();
    TestEqual(TEXT("Saved order is unchanged"), Bundle.Annotations[0].Text, FString(TEXT("사용자 주석")));

    // OK button.
    TestTrue(TEXT("OK button"), R12Click(Tab, TEXT("괜찮음")));
    TestEqual(TEXT("The first request is confirmed"), Disk(A).Status, FString(TEXT("resolved")));
    TestEqual(TEXT("Count follows"), R12CountLine(Tab), FString(TEXT("AI 확인 요청 2개")));
    TestTrue(TEXT("Confirmed is folded away"), R12Shows(Tab, TEXT("끝난 대화 1개")));

    // Answer.
    TestTrue(TEXT("Select B"), R12Click(Tab, B, true));
    TestTrue(TEXT("The input holds the reply, not the question"), Get().IsEmpty());
    TestTrue(TEXT("Guidance"), R12Shows(Tab, TEXT("답변을 적어 저장하세요")));
    TestTrue(TEXT("Button says save answer"), R12HasButton(Tab, TEXT("답변 저장")) && !R12HasButton(Tab, TEXT("글 수정")));
    Set(TEXT("조금 빠르게\n다시 해 주세요"));
    R12Click(Tab, TEXT("답변 저장"));
    FJJReviewAnnotation Note = Disk(B);
    TestTrue(TEXT("Answer saved, question kept"), JJAnimReviewEditing::EditableMessage(Note).Text == TEXT("조금 빠르게\n다시 해 주세요") && Note.Status == TEXT("open") && Note.Frame == 1 && Note.Author == TEXT("ai"));
    TestEqual(TEXT("The text stays"), Get(), FString(TEXT("조금 빠르게\n다시 해 주세요")));
    TestTrue(TEXT("Answered row"), R12Shows(Tab, TEXT("AI가 고칠 차례")) && R12Shows(Tab, TEXT("나(take_1): 조금 빠르게")));
    TestEqual(TEXT("Count after answer"), R12CountLine(Tab), FString(TEXT("AI 확인 요청 1개")));

    // Confirmed: saving unchanged text keeps it confirmed, changed text reopens.
    TestTrue(TEXT("Resolve the answered one"), R12ClickState(Tab, B));
    TestEqual(TEXT("Confirmed with answer"), Disk(B).Status, FString(TEXT("resolved")));
    R12Click(Tab, A, true);
    R12Click(Tab, TEXT("조금 빠르게"), true);
    R12Click(Tab, TEXT("글 수정"));
    TestEqual(TEXT("Unchanged multi-line answer keeps confirmed"), Disk(B).Status, FString(TEXT("resolved")));
    Set(TEXT("역시 고쳐 주세요"));
    R12Click(Tab, TEXT("글 수정"));
    TestTrue(TEXT("A new answer reopens"), Disk(B).Status == TEXT("open") && JJAnimReviewEditing::EditableMessage(Disk(B)).Text == TEXT("역시 고쳐 주세요"));

    // Adding while an AI note is selected makes a new user note.
    const FJJReviewAnnotation BeforeAdd = Disk(B);
    Set(TEXT("새 사용자 주석"));
    R12Click(Tab, TEXT("현재 위치에 추가"));
    Note = Disk(TEXT("새 사용자 주석"));
    TestTrue(TEXT("A new user note"), Count() == 5 && Note.Author.IsEmpty() && Note.Replies.IsEmpty() && !Note.AnnotationId.IsEmpty() && Note.AnnotationId != BeforeAdd.AnnotationId);
    Note = Disk(B);
    TestTrue(TEXT("The AI note is untouched"), JJAnimReviewEditing::EditableMessage(Note).Text == JJAnimReviewEditing::EditableMessage(BeforeAdd).Text && Note.Status == BeforeAdd.Status && Note.Text == B);

    // Detach on an AI note.
    FJJReviewAnnotation Attach = Note;
    Attach.Text = JJAnimReviewEditing::EditableMessage(Note).Text;
    Attach.Images.Reset();
    Attach.Frame = Attach.EndFrame = INDEX_NONE;
    TestTrue(TEXT("Attach: ") + Error, JJAnimReviewService::EditAnnotationWithImages(R12Idle, Bundle.ContentId, Attach, TEXT("reply"),
        { R12Png(FColor::Red), R12Png(FColor::Blue) }, Error));
    R12Click(Tab, TEXT("새로고침"));
    R12Click(Tab, TEXT("역시 고쳐"), true);
    Set(TEXT("쓰던 답변"));
    TestTrue(TEXT("Detach"), R12Click(Tab, TEXT("첨부 해제")));
    Note = Disk(B);
    TestTrue(TEXT("One image gone, stored reply kept"), JJAnimReviewEditing::EditableMessage(Note).Images.Num() == 1 && JJAnimReviewEditing::EditableMessage(Note).Text == JJAnimReviewEditing::EditableMessage(BeforeAdd).Text && Note.Status == TEXT("open"));
    TestEqual(TEXT("Draft kept"), Get(), FString(TEXT("쓰던 답변")));
    TestTrue(TEXT("Still selected"), R12HasButton(Tab, TEXT("글 수정")));
    R12Click(Tab, TEXT("글 수정"));
    TestTrue(TEXT("Draft saved with the remaining image"), JJAnimReviewEditing::EditableMessage(Disk(B)).Text == TEXT("쓰던 답변") && JJAnimReviewEditing::EditableMessage(Disk(B)).Images.Num() == 1);

    // Pictures with pending, answered, confirmed and user notes together.
    Look(TEXT("mixed"), FVector2D(460, 400));
    Look(TEXT("mixed"), FVector2D(460, 700));

    // The AI withdraws a request while the answer is being written.
    TestTrue(TEXT("Select C"), R12Click(Tab, C, true));
    Set(TEXT("아직 쓰는 중"));
    Ask(R12Item(B, 1));
    R12Click(Tab, TEXT("새로고침"));
    TestTrue(TEXT("C is gone"), Disk(C).AnnotationId.IsEmpty() && !R12Shows(Tab, C));
    TestEqual(TEXT("The draft stays"), Get(), FString(TEXT("아직 쓰는 중")));
    TestTrue(TEXT("Only the selection is released"), R12HasButton(Tab, TEXT("글 수정")) && !R12HasButton(Tab, TEXT("답변 저장")));
    TestTrue(TEXT("No count line when nothing waits"), R12CountLine(Tab).IsEmpty());
    const FString Before = R12Text(Directory / Bundle.Take / TEXT("review.json"));
    R12Click(Tab, TEXT("글 수정"));
    TestEqual(TEXT("Nothing is written without a selection"), R12Text(Directory / Bundle.Take / TEXT("review.json")), Before);
    return true;
}

#endif
