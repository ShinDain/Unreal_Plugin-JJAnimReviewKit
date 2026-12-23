#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimSequence.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "Components/LineBatchComponent.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "IAnimationEditor.h"
#include "IPersonaPreviewScene.h"
#include "IPersonaToolkit.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "JJAnimReviewEngineCompat.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewNoteInput.h"
#include "JJAnimReviewNotes.h"
#include "JJAnimReviewService.h"
#include "JJAnimReviewStore.h"
#include "JJAnimReviewTargetPanel.h"
#include "JJAnimReviewTargets.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Windows/WindowsHWrapper.h"

namespace JJAnimReviewKitR10TestsPrivate
{
    constexpr EAutomationTestFlags R10TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

    const FString R10Idle = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Idle.Tutorial_Idle");
    const FString R10Walk = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Walk_Fwd.Tutorial_Walk_Fwd");

    struct FR10Menu : public SMenuAnchor
    {
        static TSharedPtr<SWidget> Content(SMenuAnchor& Anchor)
        {
            return Anchor.*(&FR10Menu::MenuContent);
        }
    };

    void R10Collect(const TSharedRef<SWidget>& Widget, const TCHAR* Type, TArray<TSharedRef<SWidget>>& Found)
    {
        if (Widget->GetType() == FName(Type))
        {
            Found.Add(Widget);
        }
        FChildren* Children = Widget->GetChildren();
        for (int32 Index = 0; Index < Children->Num(); ++Index)
        {
            R10Collect(Children->GetChildAt(Index), Type, Found);
        }
    }

    // Clicks the Occurrence-th button whose label starts with Label.
    bool R10Click(const TSharedRef<SWidget>& Root, const FString& Label, int32 Occurrence = 0)
    {
        TArray<TSharedRef<SWidget>> Buttons;
        R10Collect(Root, TEXT("SButton"), Buttons);
        for (const TSharedRef<SWidget>& Button : Buttons)
        {
            TArray<TSharedRef<SWidget>> Texts;
            R10Collect(Button, TEXT("STextBlock"), Texts);
            if (!Texts.IsEmpty() && static_cast<STextBlock&>(Texts[0].Get()).GetText().ToString().StartsWith(Label) && Occurrence-- == 0)
            {
                static_cast<SButton&>(Button.Get()).SimulateClick();
                return true;
            }
        }
        return false;
    }

    bool R10ClickContaining(const TSharedRef<SWidget>& Root, const FString& Part)
    {
        TArray<TSharedRef<SWidget>> Buttons;
        R10Collect(Root, TEXT("SButton"), Buttons);
        for (const TSharedRef<SWidget>& Button : Buttons)
        {
            TArray<TSharedRef<SWidget>> Texts;
            R10Collect(Button, TEXT("STextBlock"), Texts);
            if (!Texts.IsEmpty() && static_cast<STextBlock&>(Texts[0].Get()).GetText().ToString().Contains(Part))
            {
                static_cast<SButton&>(Button.Get()).SimulateClick();
                return true;
            }
        }
        return false;
    }

    bool R10Shows(const TSharedRef<SWidget>& Root, const FString& Part)
    {
        TArray<TSharedRef<SWidget>> Texts;
        R10Collect(Root, TEXT("STextBlock"), Texts);
        return Texts.ContainsByPredicate([&](const TSharedRef<SWidget>& Text)
        {
            return static_cast<STextBlock&>(Text.Get()).GetText().ToString().Contains(Part);
        });
    }

    bool R10Pick(const TSharedRef<SWidget>& Panel, const FString& Option)
    {
        TArray<TSharedRef<SWidget>> Combos;
        R10Collect(Panel, TEXT("SComboButton"), Combos);
        for (const TSharedRef<SWidget>& Combo : Combos)
        {
            const TSharedPtr<SWidget> Menu = FR10Menu::Content(static_cast<SComboButton&>(Combo.Get()));
            if (Menu.IsValid() && R10Click(Menu.ToSharedRef(), Option))
            {
                return true;
            }
        }
        return false;
    }

    FVector R10Vector(const FJJReviewVector& Value)
    {
        return FVector(Value.X, Value.Y, Value.Z);
    }

    FString R10Directory(const FString& Asset)
    {
        FString Root;
        FString Error;
        FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error);
        return Root / JJAnimReviewModel::AssetDirectoryKey(Asset);
    }

    FString R10Text(const FString& Path)
    {
        FString Text;
        FFileHelper::LoadFileToString(Text, *Path);
        Text.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
        return Text;
    }

    int32 R10FileCount(const FString& Directory)
    {
        TArray<FString> Files;
        IFileManager::Get().FindFilesRecursive(Files, *Directory, TEXT("*"), true, false);
        return Files.Num();
    }

    FJJReviewNewImage R10Png(const FColor& Color = FColor::Red)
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

    FJJReviewAnnotation R10Note(const FString& Text)
    {
        FJJReviewAnnotation Note;
        Note.Text = Text;
        Note.Bones = { TEXT("hand_r") };
        Note.Bone = TEXT("hand_r");
        return Note;
    }

    FJJReviewFinding R10Finding(const TCHAR* Check, const TCHAR* Severity, double Measured)
    {
        FJJReviewFinding Finding;
        Finding.Check = Check;
        Finding.Severity = Severity;
        Finding.Bone = FName(*FString::Printf(TEXT("%s_%d"), Check, int32(Measured)));
        Finding.Measured = Measured;
        Finding.Threshold = 1;
        Finding.Unit = TEXT("cm");
        return Finding;
    }
}

using namespace JJAnimReviewKitR10TestsPrivate;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR10TextTest, "JJAnimReviewKit.R10.TextAndSummary", R10TestFlags)

bool FJJAnimReviewR10TextTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewNotes;
    const FString Signature = TEXT(" [Preview pose instruction; parent-space] hand_r 1 2 3");
    FString Message;
    FString Instruction;
    SplitPoseInstruction(TEXT("팔을 올려") + Signature, Message, Instruction);
    TestTrue(TEXT("Message and pose numbers are split"), Message == TEXT("팔을 올려") && Instruction == Signature);
    SplitPoseInstruction(TEXT("그냥 글"), Message, Instruction);
    TestTrue(TEXT("Plain text is all message"), Message == TEXT("그냥 글") && Instruction.IsEmpty());

    FJJReviewAnnotation Note = R10Note(FString::ChrN(300, TEXT('a')) + TEXT("\nend"));
    Note.Amount = TEXT("little");
    TestTrue(TEXT("Default amount is not shown"), !AnnotationLine(Note).Contains(TEXT("little")) && !AnnotationLine(Note).Contains(TEXT("  ")));
    TestTrue(TEXT("List keeps the whole text and its line break"), AnnotationLine(Note, MAX_int32, true).EndsWith(TEXT("a\nend")));
    TestFalse(TEXT("The old default still cuts"), AnnotationLine(Note).Contains(TEXT("end")));
    Note.Amount = TEXT("much");
    TestTrue(TEXT("A chosen amount is shown"), AnnotationLine(Note).Contains(TEXT("much")));
    Note.Amount = TEXT("little");
    Note.Direction = TEXT("+X");
    TestTrue(TEXT("little stays with a direction"), AnnotationLine(Note).Contains(TEXT("+X little")));

    Note.AuthoredTake = TEXT("take_3");
    TestEqual(TEXT("Length changed"), AuthoredTakeLabel(Note, TEXT("take_5"), { { TEXT("take_3"), 90 }, { TEXT("take_5"), 72 } }),
        FString(TEXT("[take_3에서 작성, 그때 0–90f, 지금 0–72f]")));
    TestEqual(TEXT("Same length"), AuthoredTakeLabel(Note, TEXT("take_5"), { { TEXT("take_3"), 90 }, { TEXT("take_5"), 90 } }), FString(TEXT("[take_3에서 작성]")));
    TestEqual(TEXT("Unknown length"), AuthoredTakeLabel(Note, TEXT("take_5"), {}), FString(TEXT("[take_3에서 작성]")));

    // The summary: my own conditions first, pose numbers as one line, the direction before the notes.
    FJJReviewBundle Bundle;
    Bundle.Asset = R10Idle;
    Bundle.TakeNumber = 1;
    Bundle.Take = TEXT("take_1");
    Bundle.ContentId = TEXT("pose_md5_v2:x");
    Bundle.CheckStatus = TEXT("failed");
    for (int32 Index = 0; Index < 30; ++Index)
    {
        Bundle.Findings.Add(R10Finding(TEXT("pop"), TEXT("failed"), 100 + Index));
    }
    const FString Plain = JJAnimReviewModel::MakeMarkdown(Bundle);
    Bundle.Findings.Add(R10Finding(TEXT("partner_distance"), TEXT("failed"), 2));
    Bundle.Findings.Add(R10Finding(TEXT("box_contact"), TEXT("failed"), 5));
    Bundle.Findings.Add(R10Finding(TEXT("box_inside"), TEXT("warning"), 999));
    const FString Sorted = JJAnimReviewModel::MakeMarkdown(Bundle);
    const int32 Box = Sorted.Find(TEXT("box_contact_5"));
    const int32 Partner = Sorted.Find(TEXT("partner_distance_2"));
    const int32 Pop = Sorted.Find(TEXT("pop_129"));
    TestTrue(TEXT("Target failures come first, then by ratio"), Box != INDEX_NONE && Box < Partner && Partner < Pop);
    TestFalse(TEXT("A target warning does not jump the failures"), Sorted.Contains(TEXT("box_inside_999")));
    TestTrue(TEXT("No target failure: same order as before"), Plain.Find(TEXT("pop_129")) < Plain.Find(TEXT("pop_128")));

    Bundle.Findings.Reset();
    Note = R10Note(TEXT("팔을 올려") + Signature);
    Note.AnnotationId = TEXT("n");
    Note.AuthoredTake = Bundle.Take;
    Note.AuthoredContentId = Bundle.ContentId;
    for (int32 Index = 0; Index < 7; ++Index)
    {
        FJJReviewPoseDifference& Pose = Note.PoseInstructions.AddDefaulted_GetRef();
        Pose.Bone = FName(*FString::Printf(TEXT("bone%d"), Index));
        Pose.RotationDegrees = Index + 0.25;
    }
    Bundle.Annotations = { Note };
    FJJReviewSummaryContext Context;
    Context.Brief.Text = TEXT("더 무겁게\n끝은 천천히");
    Context.Brief.Images = { TEXT("notes/brief/00000000000000000000000000000001.png") };
    const FString Noted = JJAnimReviewModel::MakeMarkdown(Bundle, TEXT("대상: 상자(바닥)"), Context);
    TestTrue(TEXT("Direction on one line"), Noted.Contains(TEXT("방향: 더 무겁게 끝은 천천히\n방향 이미지: notes/brief/")));
    TestTrue(TEXT("Direction follows the target line"), Noted.Find(TEXT("대상: 상자")) < Noted.Find(TEXT("방향: ")));
    TestTrue(TEXT("Five largest rotations"), Noted.Contains(TEXT("포즈 지시(의도 참고용, 수치를 그대로 따르지 않는다): bone6 6.2deg 0.0cm, bone5"))
        && Noted.Contains(TEXT("bone2 ")) && !Noted.Contains(TEXT("bone1 ")) && Noted.Contains(TEXT("외 2개")));
    TestFalse(TEXT("Raw pose numbers are gone"), Noted.Contains(TEXT("Preview pose instruction")));
    Context.bBriefReadFailed = true;
    TestTrue(TEXT("Broken direction file is reported"), JJAnimReviewModel::MakeMarkdown(Bundle, FString(), Context).Contains(TEXT("방향: brief.json을 읽을 수 없음")));
    TestFalse(TEXT("No direction, no line"), JJAnimReviewModel::MakeMarkdown(Bundle).Contains(TEXT("방향")));

    // The longest direction the tab allows must not push every failure out.
    for (int32 Index = 0; Index < 30; ++Index)
    {
        Bundle.Findings.Add(R10Finding(TEXT("pop"), TEXT("failed"), 100 + Index));
    }
    Context.bBriefReadFailed = false;
    Context.Brief.Text = FString::ChrN(800, TEXT('가'));
    const FString Long = JJAnimReviewModel::MakeMarkdown(Bundle, FString(), Context);
    TestTrue(FString::Printf(TEXT("Budget holds (%d bytes)"), FTCHARToUTF8(*Long).Length()), FTCHARToUTF8(*Long).Length() <= 6000);
    TestTrue(TEXT("Longest direction, failures and the note are all there"), Long.Contains(Context.Brief.Text) && Long.Contains(TEXT("pop_129")) && Long.Contains(TEXT("팔을 올려")));

    TestEqual(TEXT("Last frame"), JJAnimReviewModel::LastFrame(3.0, 30, 1).Get(-1), 90);
    TestEqual(TEXT("NTSC"), JJAnimReviewModel::LastFrame(1.001, 30000, 1001).Get(-1), 30);
    TestFalse(TEXT("Bad rate"), JJAnimReviewModel::LastFrame(3.0, 30, 0).IsSet());
    TestFalse(TEXT("Cut in the middle of a number"), JJAnimReviewModel::LastFrameFromPosePrefix(TEXT("{\"durationSeconds\": 3, \"rateNumerator\": 30, \"rateDenominator\": 1")).IsSet());
    TestEqual(TEXT("Prefix"), JJAnimReviewModel::LastFrameFromPosePrefix(TEXT("{\"durationSeconds\": 3.0, \"rateNumerator\": 30,\n\"rateDenominator\": 1,")).Get(-1), 90);

    // Turned off conditions do not count as using the partner.
    FJJReviewResolvedTargets Targets;
    FJJReviewResolvedPartner Broken;
    Broken.Partner.Name = TEXT("p");
    Broken.Error = TEXT("no mesh");
    Targets.Partners = { Broken };
    FJJReviewDistanceRule Rule;
    Rule.Partner = TEXT("p");
    Rule.MyBone = TEXT("hand");
    Rule.PartnerBone = TEXT("hand");
    Targets.DistanceRules = { Rule };
    FJJReviewPoseData Pose;
    Pose.BoneNames = { TEXT("hand") };
    Pose.ParentIndices = { -1 };
    Pose.Samples.AddDefaulted_GetRef().ComponentTransforms.Add(FJJReviewTransform::FromTransform(FTransform::Identity));
    Pose.Samples[0].RootMotion = FJJReviewTransform::FromTransform(FTransform::Identity);
    FJJReviewSkippedCheck Skip;
    Skip.Check = TEXT("partner_distance");
    TArray<FString> Warnings;
    JJAnimReviewTargets::Evaluate(Targets, Pose, { Skip }, Warnings);
    TestTrue(TEXT("Broken partner with only skipped rules is a warning"), Warnings.ContainsByPredicate([](const FString& Warning)
    {
        return Warning.Contains(TEXT("no mesh"));
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR10FilesTest, "JJAnimReviewKit.R10.BriefAndImages", R10TestFlags)

bool FJJAnimReviewR10FilesTest::RunTest(const FString& Parameters)
{
    const FString Directory = R10Directory(R10Idle);
    if (IFileManager::Get().DirectoryExists(*Directory))
    {
        AddError(TEXT("A real review folder exists for the engine test clip; refusing to touch it."));
        return false;
    }
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Directory, false, true);
    };
    const FString Path = Directory / TEXT("brief.json");
    FString Error;
    FJJReviewBrief Empty;
    TestTrue(TEXT("No folder reads as empty"), JJAnimReviewService::ReadBrief(R10Idle, Empty, Error) && Empty.Text.IsEmpty() && Empty.Asset == R10Idle);

    // Saving works before any review exists.
    FJJReviewBrief First = Empty;
    First.Text = TEXT("첫 줄\n둘째 줄");
    FJJReviewNewImage FromFile;
    FromFile.SourcePath = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("ClaudeR10"), TEXT(".png"));
    FFileHelper::SaveArrayToFile(R10Png().Png, *FromFile.SourcePath);
    ON_SCOPE_EXIT
    {
        IFileManager::Get().Delete(*FromFile.SourcePath);
    };
    TestTrue(TEXT("Saved without a review: ") + Error, JJAnimReviewService::SaveBrief(R10Idle, Empty, First, { R10Png(), FromFile }, Error));
    TestTrue(TEXT("No complaint: ") + Error, Error.IsEmpty());
    FJJReviewBrief Saved;
    JJAnimReviewService::ReadBrief(R10Idle, Saved, Error);
    TestTrue(TEXT("Text and both images are kept"), Saved.Text == First.Text && Saved.Images.Num() == 2 && R10FileCount(Directory / TEXT("notes/brief")) == 2);

    // Refusals leave everything as it was.
    const FString Before = R10Text(Path);
    FJJReviewBrief Next = Saved;
    Next.Text = FString::ChrN(801, TEXT('a'));
    TestFalse(TEXT("801 characters"), JJAnimReviewService::SaveBrief(R10Idle, Saved, Next, {}, Error));
    TestTrue(TEXT("The limit is explained: ") + Error, Error.Contains(TEXT("800")));
    Next.Text = TEXT("다른 글");
    Error.Reset();
    TestFalse(TEXT("The file changed since it was read"), JJAnimReviewService::SaveBrief(R10Idle, Empty, Next, {}, Error));
    TestTrue(TEXT("Refresh is asked for: ") + Error, Error.Contains(TEXT("새로고침")));
    FJJReviewNewImage Missing;
    Missing.SourcePath = Directory / TEXT("nothing.png");
    Error.Reset();
    TestFalse(TEXT("One missing image"), JJAnimReviewService::SaveBrief(R10Idle, Saved, Next, { R10Png(), Missing }, Error));
    TestTrue(TEXT("Nothing changed after the refusals"), R10Text(Path) == Before && R10FileCount(Directory / TEXT("notes/brief")) == 2);

    // A review shows the direction; saving the direction again rewrites the summary.
    FJJAnimReviewRequest Request;
    Request.Asset = R10Idle;
    JJAnimReviewService::Run(Request);
    FJJReviewBundle Bundle;
    TArray<FJJReviewBundle> Takes;
    Error.Reset();
    if (!TestTrue(TEXT("Review ran: ") + Error, JJAnimReviewService::ReadLatest(R10Idle, Bundle, Takes, Error)))
    {
        return false;
    }
    const FString Summary = Directory / Bundle.Take / TEXT("review.md");
    TestTrue(TEXT("Direction in the summary"), R10Text(Summary).Contains(TEXT("방향: 첫 줄 둘째 줄\n방향 이미지: ") + Saved.Images[0]));
    const FString Json = R10Text(Directory / Bundle.Take / TEXT("review.json"));
    Next.Images.RemoveAt(0);
    Error.Reset();
    TestTrue(TEXT("Second save: ") + Error, JJAnimReviewService::SaveBrief(R10Idle, Saved, Next, {}, Error) && Error.IsEmpty());
    TestTrue(TEXT("The summary follows"), R10Text(Summary).Contains(TEXT("방향: 다른 글")) && !R10Text(Summary).Contains(Saved.Images[0]));
    TestEqual(TEXT("The detached image is deleted"), R10FileCount(Directory / TEXT("notes/brief")), 1);
    TestEqual(TEXT("review.json is untouched"), R10Text(Directory / Bundle.Take / TEXT("review.json")), Json);

    // Notes: several images at once, all or nothing.
    TestTrue(TEXT("Note with two images: ") + Error, JJAnimReviewService::EditAnnotationWithImages(R10Idle, Bundle.ContentId, R10Note(TEXT("글")), TEXT("add"), { R10Png(), FromFile }, Error));
    JJAnimReviewService::ReadLatest(R10Idle, Bundle, Takes, Error);
    if (TestTrue(TEXT("Two images on one note"), Bundle.Annotations.Num() == 1 && Bundle.Annotations[0].Images.Num() == 2))
    {
        const FString Folder = Directory / TEXT("notes") / Bundle.Annotations[0].AnnotationId;
        TestEqual(TEXT("Both files are there"), R10FileCount(Folder), 2);
        FJJReviewAnnotation Changed = Bundle.Annotations[0];
        Changed.Text = TEXT("바뀐 글");
        TestFalse(TEXT("One missing image stops the edit"), JJAnimReviewService::EditAnnotationWithImages(R10Idle, Bundle.ContentId, Changed, TEXT("update"), { R10Png(), Missing }, Error));
        JJAnimReviewService::ReadLatest(R10Idle, Bundle, Takes, Error);
        TestTrue(TEXT("The note is unchanged and nothing is left behind"), Bundle.Annotations[0].Text == TEXT("글") && Bundle.Annotations[0].Images.Num() == 2 && R10FileCount(Folder) == 2);
    }
    TestEqual(TEXT("Note clean-up leaves the direction image"), R10FileCount(Directory / TEXT("notes/brief")), 1);

    // A broken direction file never stops a review.
    FFileHelper::SaveStringToFile(TEXT("{ broken"), *Path);
    JJAnimReviewService::Run(Request);
    TestTrue(TEXT("Review with a broken file"), R10Text(Summary).Contains(TEXT("방향: brief.json을 읽을 수 없음")));
    Error.Reset();
    TestFalse(TEXT("A broken file is not overwritten"), JJAnimReviewService::SaveBrief(R10Idle, Next, Next, {}, Error));
    TestEqual(TEXT("Still the broken text"), R10Text(Path), FString(TEXT("{ broken")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR10ClipboardTest, "JJAnimReviewKit.R10.Clipboard", R10TestFlags)

bool FJJAnimReviewR10ClipboardTest::RunTest(const FString& Parameters)
{
    // Each window station has its own clipboard, so the user's clipboard stays untouched.
    const HWINSTA User = GetProcessWindowStation();
    const DWORD UserSequence = GetClipboardSequenceNumber();
    const HWINSTA Own = CreateWindowStationW(nullptr, 0, GENERIC_ALL, nullptr);
    if (!Own || !SetProcessWindowStation(Own))
    {
        AddWarning(TEXT("No separate clipboard here; skipped."));
        return true;
    }
    ON_SCOPE_EXIT
    {
        SetProcessWindowStation(User);
        CloseWindowStation(Own);
    };
    if (GetClipboardSequenceNumber() == UserSequence)
    {
        AddWarning(TEXT("The clipboard is still shared; skipped."));
        return true;
    }

    FString Status;
    const TSharedRef<SJJAnimReviewNoteInput> Input = SNew(SJJAnimReviewNoteInput).Status([&Status](const FString& Message)
    {
        Status = Message;
    });
    auto Put = [&](UINT Format, const TArray64<uint8>& Bytes)
    {
        bool bPut = false;
        if (OpenClipboard(nullptr))
        {
            EmptyClipboard();
            if (HGLOBAL Memory = GlobalAlloc(GMEM_MOVEABLE, Bytes.Num()))
            {
                FMemory::Memcpy(GlobalLock(Memory), Bytes.GetData(), Bytes.Num());
                GlobalUnlock(Memory);
                bPut = SetClipboardData(Format, Memory) != nullptr;
            }
            CloseClipboard();
        }
        return bPut;
    };
    // 3x2, rows from the top: red green blue / white black gray.
    const FColor Expected[] = { FColor(255, 0, 0), FColor(0, 255, 0), FColor(0, 0, 255), FColor(255, 255, 255), FColor(0, 0, 0), FColor(128, 128, 128) };
    auto Dib = [&](int32 Bits, uint32 Compression, bool bTopDown)
    {
        TArray64<uint8> Bytes;
        BITMAPINFOHEADER Header = {};
        Header.biSize = sizeof(Header);
        Header.biWidth = 3;
        Header.biHeight = bTopDown ? -2 : 2;
        Header.biPlanes = 1;
        Header.biBitCount = WORD(Bits);
        Header.biCompression = Compression;
        Bytes.Append(reinterpret_cast<const uint8*>(&Header), sizeof(Header));
        if (Compression == BI_BITFIELDS)
        {
            const uint32 Masks[] = { 0x00ff0000, 0x0000ff00, 0x000000ff };
            Bytes.Append(reinterpret_cast<const uint8*>(Masks), sizeof(Masks));
        }
        for (int32 Row = 0; Row < 2; ++Row)
        {
            const int32 Y = bTopDown ? Row : 1 - Row;
            for (int32 X = 0; X < 3; ++X)
            {
                const FColor Pixel = Expected[Y * 3 + X];
                Bytes.Append({ Pixel.B, Pixel.G, Pixel.R });
                if (Bits == 32)
                {
                    Bytes.Add(0); // Screen captures leave alpha at zero.
                }
            }
            while (Bits == 24 && (Bytes.Num() - sizeof(Header)) % 4 != 0)
            {
                Bytes.Add(0);
            }
        }
        return Bytes;
    };
    auto Pasted = [&](const TCHAR* Label)
    {
        Input->ClearImages();
        Status.Reset();
        R10Click(Input, TEXT("이미지 붙여넣기"));
        FImage Image;
        if (!TestTrue(FString::Printf(TEXT("%s is pasted: %s"), Label, *Status), Input->GetImages().Num() == 1
            && FImageUtils::DecompressImage(Input->GetImages()[0].Png.GetData(), Input->GetImages()[0].Png.Num(), Image)))
        {
            return;
        }
        Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
        bool bSame = Image.SizeX == 3 && Image.SizeY == 2;
        for (int32 Index = 0; bSame && Index < 6; ++Index)
        {
            bSame = Image.AsBGRA8()[Index] == Expected[Index];
        }
        TestTrue(FString::Printf(TEXT("%s keeps colours, order and is opaque"), Label), bSame);
        TestTrue(TEXT("The size is shown"), R10Shows(Input, TEXT("붙여넣은 이미지 3×2")));
    };

    if (!TestTrue(TEXT("The clipboard accepts data"), Put(CF_DIB, Dib(32, BI_RGB, false))))
    {
        return false;
    }
    Pasted(TEXT("32 bit"));
    Put(CF_DIB, Dib(32, BI_RGB, true));
    Pasted(TEXT("32 bit from the top"));
    Put(CF_DIB, Dib(32, BI_BITFIELDS, false));
    Pasted(TEXT("32 bit with masks"));
    Put(CF_DIB, Dib(24, BI_RGB, false));
    Pasted(TEXT("24 bit"));

    FImage Source(3, 2, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
    for (int32 Index = 0; Index < 6; ++Index)
    {
        Source.AsBGRA8()[Index] = Expected[Index];
    }
    TArray64<uint8> Png;
    FImageUtils::CompressImage(Png, TEXT("png"), Source);
    Put(RegisterClipboardFormatW(L"PNG"), Png);
    Pasted(TEXT("PNG"));

    // Refused: nothing, and a picture that claims more pixels than it holds.
    TArray64<uint8> Short = Dib(32, BI_RGB, false);
    Short.SetNum(sizeof(BITMAPINFOHEADER) + 4);
    AddExpectedError(TEXT("Bmp read would overrun buffer"), EAutomationExpectedErrorFlags::Contains, 0);
    Put(CF_DIB, Short);
    Input->ClearImages();
    Status.Reset();
    R10Click(Input, TEXT("이미지 붙여넣기"));
    TestTrue(TEXT("A cut picture is refused with a message"), Input->GetImages().IsEmpty() && !Status.IsEmpty());
    if (OpenClipboard(nullptr))
    {
        EmptyClipboard();
        CloseClipboard();
    }
    Status.Reset();
    R10Click(Input, TEXT("이미지 붙여넣기"));
    TestTrue(TEXT("An empty clipboard is explained"), Input->GetImages().IsEmpty() && !Status.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR10PlacementTest, "JJAnimReviewKit.R10.PanelPlacement", R10TestFlags)

bool FJJAnimReviewR10PlacementTest::RunTest(const FString& Parameters)
{
    const FString Directory = R10Directory(R10Idle);
    if (IFileManager::Get().DirectoryExists(*Directory))
    {
        AddError(TEXT("A real review folder exists for the engine test clip; refusing to touch it."));
        return false;
    }
    FString Error;
    const TStrongObjectPtr<UAnimSequence> Idle(JJAnimReviewEngineCompat::LoadAnimation(R10Idle, Error));
    auto* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
    if (!TestTrue(TEXT("Clip and editor are available"), Idle.IsValid() && Subsystem))
    {
        return false;
    }
    Subsystem->OpenEditorForAsset(Idle.Get());
    ON_SCOPE_EXIT
    {
        Subsystem->CloseAllEditorsForAsset(Idle.Get());
        IFileManager::Get().DeleteDirectory(*Directory, false, true);
    };
    IAssetEditorInstance* Instance = Subsystem->FindEditorForAsset(Idle.Get(), false);
    if (!TestNotNull(TEXT("Animation editor opened"), Instance))
    {
        return false;
    }
    const TSharedRef<IAnimationEditor> Editor = StaticCastSharedRef<IAnimationEditor>(static_cast<IAnimationEditor*>(Instance)->AsShared());
    FString Status;
    auto Disk = [&]()
    {
        FJJReviewTargets Value;
        JJAnimReviewService::ReadTargets(R10Idle, Value, Error);
        return Value;
    };
    auto Open = [&](const FJJReviewTargets& Start)
    {
        JJAnimReviewService::SaveTargets(R10Idle, Disk(), Start, Error);
        TSharedRef<SJJAnimReviewTargetPanel> Panel = SNew(SJJAnimReviewTargetPanel).Editor(TWeakPtr<IAnimationEditor>(Editor))
            .Status([&Status](const FString& Message)
            {
                Status = Message;
            });
        Panel->Reload(false);
        return Panel;
    };
    FJJReviewTargets Empty;
    Empty.Asset = R10Idle;
    const FTransform Me = Editor->GetPersonaToolkit()->GetPreviewMeshComponent()->GetComponentTransform();

    // I hang on a partner far away; new things still appear in front of me.
    FJJReviewPartner Host;
    Host.Name = TEXT("host");
    Host.Animation = R10Idle;
    Host.Align = TEXT("attach_me");
    Host.Socket = TEXT("hand_r");
    Host.LocationCm = JJAnimReviewTargets::Vector(FVector(300, 200, 50));
    Host.RotationDegrees = JJAnimReviewTargets::Vector(FVector(0, 0, 70));
    FJJReviewTargets Targets = Empty;
    Targets.Partners = { Host };
    TSharedRef<SJJAnimReviewTargetPanel> Panel = Open(Targets);
    FTransform World;
    FVector Size;
    const FTransform Front(FRotator::ZeroRotator, FVector(0, 80, 25));
    TestTrue(TEXT("Add a box"), R10Click(Panel, TEXT("추가")));
    TestTrue(FString::Printf(TEXT("The box is in front of me: %s"), Panel->GetWorldBox(0, World, Size) ? *World.GetRelativeTransform(Me).ToHumanReadableString() : *Status),
        Panel->GetWorldBox(0, World, Size) && World.GetRelativeTransform(Me).Equals(Front, 0.05));
    TestTrue(TEXT("Add a partner"), R10Click(Panel, TEXT("상대 추가")));
    TestTrue(FString::Printf(TEXT("The partner is in front of me: %s"), Panel->GetWorldPartner(1, World) ? *World.GetRelativeTransform(Me).ToHumanReadableString() : *Status),
        Panel->GetWorldPartner(1, World) && World.GetRelativeTransform(Me).GetLocation().Equals(FVector(0, 100, 0), 0.05));
    Panel->Close();

    // Without a host the stored numbers are the same as always.
    Panel = Open(Empty);
    R10Click(Panel, TEXT("추가"));
    Panel->Close();
    const FJJReviewTargets Alone = Disk();
    TestTrue(TEXT("Plain numbers without a host: ") + Status, Alone.Boxes.Num() == 1 && R10Vector(Alone.Boxes[0].LocationCm).Equals(FVector(0, 80, 25), 1.e-6)
        && R10Vector(Alone.Boxes[0].RotationDegrees).IsZero());

    // The first partner is broken: the box goes to the second, and a lost place is told after the save message.
    FJJReviewPartner Broken = Host;
    Broken.Name = TEXT("broken");
    Broken.Align = TEXT("offset");
    Broken.Socket = NAME_None;
    Broken.Animation = TEXT("/Game/ClaudeTest/Nothing.Nothing");
    FJJReviewPartner Healthy = Broken;
    Healthy.Name = TEXT("healthy");
    Healthy.Animation = R10Idle;
    Targets = Alone;
    Targets.Partners = { Broken, Healthy };
    Panel = Open(Targets);
    Panel->Select(0);
    TestTrue(TEXT("Pick a partner bone"), R10Pick(Panel, TEXT("상대 본/소켓")));
    Panel->Close();
    const FJJReviewTargets Hung = Disk();
    TestTrue(TEXT("The healthy partner is chosen: ") + Status, Hung.Boxes.Num() == 1 && Hung.Boxes[0].Anchor.Kind == TEXT("partner") && Hung.Boxes[0].Anchor.Partner == TEXT("healthy"));

    Targets.Partners[0].Align = TEXT("attach_to_me");
    Targets.Partners[0].Socket = TEXT("hand_r");
    Panel = Open(Targets);
    Panel->SelectPartner(0);
    TestTrue(TEXT("Change how the broken partner is aligned"), R10Pick(Panel, TEXT("시작 위치 차이")));
    Panel->Close();
    TestTrue(TEXT("Saved and told: ") + Status, Status.Contains(TEXT("저장했습니다")) && Status.Contains(TEXT("기존 배치 값을 유지합니다")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR10TabTest, "JJAnimReviewKit.R10.Tab", R10TestFlags)

bool FJJAnimReviewR10TabTest::RunTest(const FString& Parameters)
{
    const FString Directory = R10Directory(R10Idle);
    const FString WalkDirectory = R10Directory(R10Walk);
    if (IFileManager::Get().DirectoryExists(*Directory) || IFileManager::Get().DirectoryExists(*WalkDirectory))
    {
        AddError(TEXT("A real review folder exists for the engine test clips; refusing to touch it."));
        return false;
    }
    FString Error;
    const TStrongObjectPtr<UAnimSequence> Idle(JJAnimReviewEngineCompat::LoadAnimation(R10Idle, Error));
    const TStrongObjectPtr<UAnimSequence> Walk(JJAnimReviewEngineCompat::LoadAnimation(R10Walk, Error));
    auto* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
    if (!TestTrue(TEXT("Clips and editor are available"), Idle.IsValid() && Walk.IsValid() && Subsystem))
    {
        return false;
    }
    Subsystem->OpenEditorForAsset(Idle.Get());
    ON_SCOPE_EXIT
    {
        Subsystem->CloseAllEditorsForAsset(Idle.Get());
        Subsystem->CloseAllEditorsForAsset(Walk.Get());
        IFileManager::Get().DeleteDirectory(*Directory, false, true);
        IFileManager::Get().DeleteDirectory(*WalkDirectory, false, true);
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
    R10Collect(Tab, TEXT("SJJAnimReviewNoteInput"), Inputs);
    if (!TestEqual(TEXT("Direction input and note input"), Inputs.Num(), 2))
    {
        return false;
    }
    SJJAnimReviewNoteInput& Brief = static_cast<SJJAnimReviewNoteInput&>(Inputs[0].Get());
    SJJAnimReviewNoteInput& Note = static_cast<SJJAnimReviewNoteInput&>(Inputs[1].Get());
    auto Set = [](SJJAnimReviewNoteInput& Input, const TCHAR* Text)
    {
        Input.SetText(FText::FromString(Text));
    };
    auto Get = [](const SJJAnimReviewNoteInput& Input)
    {
        return Input.GetText().ToString().Replace(TEXT("\r\n"), TEXT("\n"));
    };
    auto Notes = [&](const FString& Asset)
    {
        FJJReviewBundle Bundle;
        TArray<FJJReviewBundle> Takes;
        JJAnimReviewService::ReadLatest(Asset, Bundle, Takes, Error);
        return Bundle.Annotations;
    };

    // Lays the tab out in a window: the note list keeps a usable height and scrolls by itself, and the end of the tab can be reached.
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
                const FString Picture = FPaths::ProjectSavedDir() / FString::Printf(TEXT("JJAnimReview/ClaudeR11_%s_%d_%s.png"), Label, int32(Size.Y), Part);
                FImageUtils::SaveImageByExtension(*Picture, FImageView(Pixels.GetData(), Extent.X, Extent.Y));
            }
        };
        Tick();
        TArray<TSharedRef<SWidget>> Lists;
        R10Collect(Tab, TEXT("SScrollBox"), Lists);
        // The whole tab scrolls too, so the note list is the innermost scroll box that holds the rows.
        TSharedPtr<SWidget> List;
        for (const TSharedRef<SWidget>& Item : Lists)
        {
            if (R10Shows(Item, TEXT("[take_2에서 작성")))
            {
                List = Item;
            }
        }
        SScrollBox& Outer = static_cast<SScrollBox&>(Lists[0].Get());
        Shot(TEXT("top"));
        if (List.IsValid())
        {
            const double Height = List->GetTickSpaceGeometry().GetLocalSize().Y;
            const double Wanted = static_cast<SScrollBox&>(*List).GetScrollOffsetOfEnd() + Height;
            AddInfo(FString::Printf(TEXT("R10TAB %s window %s: list %.0f of %.0f, tab %.0f"), Label, *Size.ToString(), Height, Wanted, Outer.GetTickSpaceGeometry().GetLocalSize().Y));
            TestTrue(FString::Printf(TEXT("R11 F1: %s, window %.0f: the note list is usable: %.0f"), Label, Size.Y, Height), Height >= 159);
            TestTrue(FString::Printf(TEXT("R11 F1: %s, window %.0f: the note list scrolls by itself instead of growing: %.0f"), Label, Size.Y, Height), Height <= FMath::Max(161.0, Size.Y));
        }
        Outer.ScrollToEnd();
        Tick();
        Tick();
        // Arranged now: a widget that is scrolled out of view keeps an old geometry.
        TArray<TSharedRef<SWidget>> Content;
        R10Collect(Lists[0], TEXT("SScrollPanel"), Content);
        const FGeometry View = Content[0]->GetTickSpaceGeometry();
        FArrangedChildren Arranged(EVisibility::Visible);
        Content[0]->ArrangeChildren(View, Arranged);
        const FGeometry& Last = Arranged[Arranged.Num() - 1].Geometry;
        const double Cut = Last.GetLocalPositionAtCoordinates(FVector2D(0, 1)).Y - View.GetLocalSize().Y;
        TestTrue(FString::Printf(TEXT("R11 F1: %s, window %.0f: the end of the tab can be reached, %.0f px are cut"), Label, Size.Y, Cut), Cut <= 1);
        Shot(TEXT("end"));
        Outer.ScrollToStart();
        Tick();
        Window->SetContent(SNullWidget::NullWidget);
        FSlateApplication::Get().DestroyWindowImmediately(Window);
        Dock->SetContent(Tab);
    };
    Look(TEXT("empty"), FVector2D(460, 400));
    Look(TEXT("empty"), FVector2D(460, 700));

    // Before any review.
    Set(Brief, TEXT("전체 방향\n둘째 줄"));
    TestTrue(TEXT("Save the direction without a review"), R10Click(Tab, TEXT("방향 저장")));
    FJJReviewBrief Saved;
    JJAnimReviewService::ReadBrief(R10Idle, Saved, Error);
    TestEqual(TEXT("Direction on disk"), Saved.Text.Replace(TEXT("\r\n"), TEXT("\n")), FString(TEXT("전체 방향\n둘째 줄")));

    FJJAnimReviewRequest Request;
    Request.Asset = R10Idle;
    JJAnimReviewService::Run(Request);
    Set(Brief, TEXT("저장 안 한 방향"));
    Set(Note, TEXT("첫 주석\n둘째 줄"));
    R10Click(Tab, TEXT("새로고침"));
    TestTrue(TEXT("Refresh keeps both drafts"), Get(Brief) == TEXT("저장 안 한 방향") && Get(Note) == TEXT("첫 주석\n둘째 줄"));

    TestTrue(TEXT("Add"), R10Click(Tab, TEXT("현재 위치에 추가")));
    TArray<FJJReviewAnnotation> Disk = Notes(R10Idle);
    if (!TestEqual(TEXT("One note saved"), Disk.Num(), 1))
    {
        return false;
    }
    TestTrue(TEXT("Whole text, no default amount"), Disk[0].Text.Replace(TEXT("\r\n"), TEXT("\n")) == TEXT("첫 주석\n둘째 줄") && Disk[0].Amount.IsEmpty());
    TestTrue(TEXT("The input is cleared after saving"), Get(Note).IsEmpty());
    Set(Note, TEXT("두번째"));
    R10Click(Tab, TEXT("현재 위치에 추가"));

    // A row button must not touch the draft, and the draft must not touch the row.
    Set(Note, TEXT("쓰던 글"));
    TestTrue(TEXT("Resolve the first row"), R10Click(Tab, TEXT("해결")));
    Disk = Notes(R10Idle);
    TestTrue(TEXT("Only the status changed"), Disk.Num() == 2 && Disk[0].Status == TEXT("resolved") && Disk[0].Text.StartsWith(TEXT("첫 주석")) && Get(Note) == TEXT("쓰던 글"));

    TestTrue(TEXT("Select the second row"), R10ClickContaining(Tab, TEXT("두번째")));
    TestEqual(TEXT("The text is loaded"), Get(Note), FString(TEXT("두번째")));
    Set(Note, TEXT("두번째 수정"));
    TestTrue(TEXT("Reopen the first row meanwhile"), R10Click(Tab, TEXT("다시 열기")));
    TestEqual(TEXT("The edit in progress stays"), Get(Note), FString(TEXT("두번째 수정")));
    R10Click(Tab, TEXT("선택 주석 수정"));
    Disk = Notes(R10Idle);
    TestTrue(TEXT("The selected note is updated, not the other"), Disk.Num() == 2 && Disk[0].Text.StartsWith(TEXT("첫 주석")) && Disk[0].Status == TEXT("open") && Disk[1].Text == TEXT("두번째 수정"));

    // A shorter new version with an image on a carried note.
    JJAnimReviewService::EditAnnotationWithImages(R10Idle, [&]()
    {
        FJJReviewBundle Bundle;
        TArray<FJJReviewBundle> Takes;
        JJAnimReviewService::ReadLatest(R10Idle, Bundle, Takes, Error);
        return Bundle.ContentId;
    }(), Disk[1], TEXT("update"), { R10Png(), R10Png(FColor::Blue) }, Error);
    {
        FString Root;
        FJJAnimReviewStore Store;
        TArray<FJJReviewBundle> Takes;
        FJJReviewPoseData Pose;
        FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error);
        if (TestTrue(TEXT("Second take prepared: ") + Error, Store.Open(Root, R10Idle, Error) && Store.ReadTakes(Takes, Error) && Store.ReadPose(Takes.Last(), Pose, Error)))
        {
            Pose.Samples.SetNum(Pose.Samples.Num() - 10);
            Pose.DurationSeconds = Pose.Samples.Last().TimeSeconds;
            FJJReviewBundle Next = Takes.Last();
            TestTrue(TEXT("New content"), JJAnimReviewModel::ComputeContentId(Pose, Next.ContentId, Error));
            Pose.ContentId = Next.ContentId;
            Next.Annotations.Reset();
            Next.Findings.Reset();
            JJAnimReviewModel::SelectTake(Next, &Takes.Last(), TEXT("2026-12-23T00:00:00Z"));
            for (FJJReviewAnnotation& Carried : Next.Annotations)
            {
                Carried.AuthoredTake = Next.Take;
                Carried.AuthoredContentId = Next.ContentId;
                Carried.bFromPreviousVersion = false;
            }
            TestTrue(TEXT("Second take saved: ") + Error, Store.Save(Next, Pose, Error));
        }
    }
    JJAnimReviewService::Run(Request);
    const FString Summary = R10Text(Directory / TEXT("take_3/review.md"));
    TestTrue(TEXT("The summary tells both lengths"), Summary.Contains(TEXT("[take_2에서 작성, 그때 0–")) && Summary.Contains(TEXT("f, 지금 0–")));
    R10Click(Tab, TEXT("새로고침"));
    TestTrue(TEXT("The list tells both lengths"), R10Shows(Tab, TEXT("[take_2에서 작성, 그때 0–")));
    R10ClickContaining(Tab, TEXT("두번째 수정"));
    Set(Note, TEXT("이어 쓰기"));
    TestTrue(TEXT("Detach one image of the carried note"), R10Click(Tab, TEXT("첨부 해제")));
    TestEqual(TEXT("The text in progress stays"), Get(Note), FString(TEXT("이어 쓰기")));
    R10Click(Tab, TEXT("선택 주석 수정"));
    Disk = Notes(R10Idle);
    TestTrue(TEXT("The selection followed the renamed note"), Disk.Num() == 2 && Disk[1].Text == TEXT("이어 쓰기") && Disk[1].Images.Num() == 1);

    // Pictures of the tab for a person to look at (needs a renderer).
    FString Long;
    for (int32 Index = 0; Index < 12; ++Index)
    {
        Long += TEXT("손이 상자 손잡이에 닿기 전에 어깨가 먼저 돌아가야 합니다. ");
    }
    Set(Note, *Long);
    R10Click(Tab, TEXT("현재 위치에 추가"));
    Look(TEXT("few"), FVector2D(460, 700));
    Look(TEXT("few"), FVector2D(460, 400));
    for (int32 Index = 0; Index < 25; ++Index)
    {
        Set(Note, *FString::Printf(TEXT("많은 주석 %d"), Index));
        R10Click(Tab, TEXT("현재 위치에 추가"));
    }
    Look(TEXT("many"), FVector2D(460, 700));

    Set(Brief, TEXT("전체 방향\n둘째 줄"));
    R10Click(Tab, TEXT("방향 저장"));
    JJAnimReviewService::ReadBrief(R10Idle, Saved, Error);
    TestFalse(TEXT("F5: line breaks are saved as one character"), Saved.Text.Contains(TEXT("\r")));

    // R11 F2: the direction file changes behind the tab.
    const TCHAR* Conflict = TEXT("파일의 클립 방향이 바뀌었습니다");
    auto Behind = [&](const TCHAR* Text)
    {
        FJJReviewBrief Now;
        JJAnimReviewService::ReadBrief(R10Idle, Now, Error);
        FJJReviewBrief Next = Now;
        Next.Text = Text;
        TestTrue(TEXT("Changed behind the tab: ") + Error, JJAnimReviewService::SaveBrief(R10Idle, Now, Next, {}, Error));
    };
    Behind(TEXT("밖에서\r\n고침"));
    R10Click(Tab, TEXT("새로고침"));
    TestTrue(TEXT("F2: an untouched direction follows the file: ") + Get(Brief), Get(Brief) == TEXT("밖에서\n고침") && !R10Shows(Tab, Conflict));
    Behind(TEXT("또 고침"));
    R10Click(Tab, TEXT("새로고침"));
    TestTrue(TEXT("F2: old CRLF text does not count as an edit: ") + Get(Brief), Get(Brief) == TEXT("또 고침") && !R10Shows(Tab, Conflict));
    Set(Brief, TEXT("쓰는 중"));
    R10Click(Tab, TEXT("새로고침"));
    TestTrue(TEXT("F2: nothing changed, nothing told"), Get(Brief) == TEXT("쓰는 중") && !R10Shows(Tab, Conflict));
    Behind(TEXT("세 번째"));
    R10Click(Tab, TEXT("새로고침"));
    TestTrue(TEXT("F2: the text in progress stays and the change is told"), Get(Brief) == TEXT("쓰는 중") && R10Shows(Tab, Conflict));
    Set(Brief, TEXT("전체 방향\n둘째 줄"));
    R10Click(Tab, TEXT("방향 저장"));
    JJAnimReviewService::ReadBrief(R10Idle, Saved, Error);
    TestEqual(TEXT("F2: saving after the notice works"), Saved.Text, FString(TEXT("전체 방향\n둘째 줄")));

    // F3: one failed read must not lose which note is being edited.
    R10ClickContaining(Tab, TEXT("첫 주석"));
    Set(Note, TEXT("첫 주석 고침"));
    const FString Real = Directory / TEXT("take_3/review.json");
    IFileManager::Get().Move(*(Real + TEXT(".away")), *Real);
    R10Click(Tab, TEXT("새로고침"));
    R10Click(Tab, TEXT("새로고침"));
    IFileManager::Get().Move(*Real, *(Real + TEXT(".away")));
    R10Click(Tab, TEXT("새로고침"));
    R10Click(Tab, TEXT("선택 주석 수정"));
    TestTrue(TEXT("F3: the edited note is still selected after a failed refresh"), Notes(R10Idle)[0].Text == TEXT("첫 주석 고침"));
    R10ClickContaining(Tab, TEXT("첫 주석"));

    // Another clip without a review: nothing of this clip may follow.
    R10ClickContaining(Tab, TEXT("첫 주석"));
    Set(Note, TEXT("다른 클립에 저장되면 안 됨"));
    Set(Brief, TEXT("이 방향도 안 됨"));
    Editor->GetPersonaToolkit()->GetPreviewScene()->SetPreviewAnimationAsset(Walk.Get());
    TestTrue(TEXT("Drafts are dropped with the clip"), Get(Note).IsEmpty() && Get(Brief).IsEmpty());
    const FString Before = R10Text(Directory / TEXT("take_3/review.json"));
    Set(Note, TEXT("워크 글"));
    R10Click(Tab, TEXT("현재 위치에 추가"));
    R10Click(Tab, TEXT("선택 주석 수정"));
    TestTrue(TEXT("Notes need a review"), R10Text(Directory / TEXT("take_3/review.json")) == Before && !IFileManager::Get().DirectoryExists(*(WalkDirectory / TEXT("take_1"))));
    Set(Brief, TEXT("워크 방향"));
    R10Click(Tab, TEXT("방향 저장"));
    FJJReviewBrief WalkBrief;
    JJAnimReviewService::ReadBrief(R10Walk, WalkBrief, Error);
    JJAnimReviewService::ReadBrief(R10Idle, Saved, Error);
    TestTrue(TEXT("The direction goes to the clip on screen"), WalkBrief.Text == TEXT("워크 방향") && Saved.Text.StartsWith(TEXT("전체 방향")));
    Editor->GetPersonaToolkit()->GetPreviewScene()->SetPreviewAnimationAsset(Idle.Get());
    TestTrue(TEXT("Back to the first clip: ") + Get(Brief), Get(Brief) == TEXT("전체 방향\n둘째 줄"));
    return true;
}

#endif
