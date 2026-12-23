#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimSequence.h"
#include "Components/LineBatchComponent.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "IAnimationEditor.h"
#include "JJAnimReviewEngineCompat.h"
#include "JJAnimReviewFindings.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewService.h"
#include "JJAnimReviewStore.h"
#include "JJAnimReviewTargetPanel.h"
#include "JJAnimReviewTargets.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/ITransaction.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

namespace JJAnimReviewKitR9aTestsPrivate
{
    constexpr EAutomationTestFlags R9aTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

    const FString R9aFake = TEXT("/Game/ClaudeTest/Fake.Fake");
    // Engine content, so the plugin tests need no project assets.
    const FString R9aIdle = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Idle.Tutorial_Idle");
    const FString R9aWalk = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Walk_Fwd.Tutorial_Walk_Fwd");

    // SMenuAnchor keeps its content protected; reading it through a derived class avoids opening real popup windows.
    struct FR9aMenu : public SMenuAnchor
    {
        static TSharedPtr<SWidget> Content(SMenuAnchor& Anchor)
        {
            return Anchor.*(&FR9aMenu::MenuContent);
        }
    };

    void R9aCollect(const TSharedRef<SWidget>& Widget, const TCHAR* Type, TArray<TSharedRef<SWidget>>& Found)
    {
        if (Widget->GetType() == FName(Type))
        {
            Found.Add(Widget);
        }
        FChildren* Children = Widget->GetChildren();
        for (int32 Index = 0; Index < Children->Num(); ++Index)
        {
            R9aCollect(Children->GetChildAt(Index), Type, Found);
        }
    }

    // Clicks the named entry of whichever drop-down in the panel offers it.
    bool R9aPick(const TSharedRef<SWidget>& Panel, const FString& Option)
    {
        TArray<TSharedRef<SWidget>> Combos;
        R9aCollect(Panel, TEXT("SComboButton"), Combos);
        for (const TSharedRef<SWidget>& Combo : Combos)
        {
            const TSharedPtr<SWidget> Menu = FR9aMenu::Content(static_cast<SComboButton&>(Combo.Get()));
            TArray<TSharedRef<SWidget>> Buttons;
            if (Menu.IsValid())
            {
                R9aCollect(Menu.ToSharedRef(), TEXT("SButton"), Buttons);
            }
            for (const TSharedRef<SWidget>& Button : Buttons)
            {
                TArray<TSharedRef<SWidget>> Texts;
                R9aCollect(Button, TEXT("STextBlock"), Texts);
                if (!Texts.IsEmpty() && static_cast<STextBlock&>(Texts[0].Get()).GetText().ToString() == Option)
                {
                    static_cast<SButton&>(Button.Get()).SimulateClick();
                    return true;
                }
            }
        }
        return false;
    }

    FJJReviewBox R9aBox(const FString& Name, const FVector& Location, const FVector& Size = FVector(20))
    {
        FJJReviewBox Box;
        Box.Name = Name;
        Box.LocationCm = JJAnimReviewTargets::Vector(Location);
        Box.SizeCm = JJAnimReviewTargets::Vector(Size);
        return Box;
    }

    FJJReviewBoxRule R9aRule(const FString& Box, const TCHAR* Kind, const TCHAR* Face = TEXT("any"),
        const TCHAR* Bone = TEXT("hand"), int32 Start = -1, int32 End = -1)
    {
        FJJReviewBoxRule Rule;
        Rule.Box = Box;
        Rule.Kind = Kind;
        Rule.Face = Face;
        Rule.Bones = { FName(Bone) };
        Rule.StartFrame = Start;
        Rule.EndFrame = End;
        return Rule;
    }

    FJJReviewTargets R9aTargets(const FString& Asset, const TArray<FJJReviewBox>& Boxes, const TArray<FJJReviewBoxRule>& Rules = {})
    {
        FJJReviewTargets Targets;
        Targets.Asset = Asset;
        Targets.Boxes = Boxes;
        Targets.Rules = Rules;
        return Targets;
    }

    // One sample per hand X; the root moves by RootStep every frame.
    FJJReviewPoseData R9aPose(const TArray<double>& HandX, double RootStep = 0)
    {
        FJJReviewPoseData Pose;
        Pose.BoneNames = { TEXT("root"), TEXT("hand") };
        Pose.ParentIndices = { -1, 0 };
        for (int32 Frame = 0; Frame < HandX.Num(); ++Frame)
        {
            FJJReviewPoseSample& Sample = Pose.Samples.AddDefaulted_GetRef();
            Sample.SourceFrame = Frame;
            Sample.TimeSeconds = Frame / 30.0;
            Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(FTransform(FVector(RootStep * Frame, 0, 0))));
            Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(FTransform(FVector(HandX[Frame], 0, 0))));
            Sample.RootMotion = FJJReviewTransform::FromTransform(FTransform::Identity);
        }
        return Pose;
    }

    FJJReviewResolvedTargets R9aResolved(const FJJReviewTargets& Targets)
    {
        FJJReviewResolvedTargets Result;
        Result.Rules = Targets.Rules;
        for (const FJJReviewBox& Box : Targets.Boxes)
        {
            FJJReviewResolvedBox& Item = Result.Boxes.AddDefaulted_GetRef();
            Item.Box = Box;
            Item.Bone = Box.Anchor.Socket;
        }
        return Result;
    }

    FString R9aDirectory(const FString& Output, const FString& Asset)
    {
        FString Root;
        FString Error;
        FJJAnimReviewStore::ResolveOutputRoot(Output, Root, Error);
        return Root / JJAnimReviewModel::AssetDirectoryKey(Asset);
    }

    bool R9aExists(const FString& Path)
    {
        return IFileManager::Get().FileExists(*Path);
    }
}

using namespace JJAnimReviewKitR9aTestsPrivate;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9aGapTest, "JJAnimReviewKit.R9a.Distance", R9aTestFlags)

bool FJJAnimReviewR9aGapTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewTargets;
    const FVector Size(20);
    const FTransform Box = FTransform::Identity;
    FJJReviewBoxRule Face = R9aRule(TEXT("b"), TEXT("contact"), TEXT("+X"));
    TestEqual(TEXT("Face: exactly touching"), Gap(Box, Size, FVector(12, 0, 0), Face), 0.0);
    TestEqual(TEXT("Face: apart"), Gap(Box, Size, FVector(17, 0, 0), Face), 5.0);
    TestEqual(TEXT("Face: pushed in"), Gap(Box, Size, FVector(7, 0, 0), Face), -5.0);
    TestEqual(TEXT("Face: beside the face is a distance"), Gap(Box, Size, FVector(10, 15, 0), Face), 3.0);
    TestEqual(TEXT("Face: overlapping the edge is zero"), Gap(Box, Size, FVector(10, 11, 0), Face), 0.0);
    Face.Face = TEXT("-X");
    TestEqual(TEXT("Opposite face"), Gap(Box, Size, FVector(-17, 0, 0), Face), 5.0);

    const FJJReviewBoxRule Any = R9aRule(TEXT("b"), TEXT("contact"));
    TestEqual(TEXT("Any: apart"), Gap(Box, Size, FVector(0, 0, 15), Any), 3.0);
    TestEqual(TEXT("Any: inside"), Gap(Box, Size, FVector::ZeroVector, Any), -12.0);
    const FJJReviewBoxRule Avoid = R9aRule(TEXT("b"), TEXT("avoid"));
    TestEqual(TEXT("Avoid: outside is negative"), Gap(Box, Size, FVector(20, 0, 0), Avoid), -8.0);
    TestEqual(TEXT("Avoid: inside"), Gap(Box, Size, FVector(9, 0, 0), Avoid), 3.0);
    TestFalse(TEXT("Tolerance edge is allowed"), Violates(Box, Size, FVector(10, 0, 0), Avoid));
    TestTrue(TEXT("Beyond tolerance fails"), Violates(Box, Size, FVector(9.9, 0, 0), Avoid));

    FJJReviewBox Turned = R9aBox(TEXT("b"), FVector(100, 0, 0));
    Turned.RotationDegrees.Z = 90;
    Face.Face = TEXT("+X");
    TestTrue(TEXT("Faces turn with the box; anchor scale does not resize it"), FMath::IsNearlyEqual(
        Gap(BoxTransform(Turned, FTransform(FQuat::Identity, FVector::ZeroVector, FVector(2))), Size, FVector(200, 17, 0), Face), 5.0, 1.e-6));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9aEvaluateTest, "JJAnimReviewKit.R9a.Evaluate", R9aTestFlags)

bool FJJAnimReviewR9aEvaluateTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewTargets;
    TArray<FString> Warnings;
    const TArray<FJJReviewBox> Boxes = { R9aBox(TEXT("상자"), FVector::ZeroVector) };
    // +X face at 10, radius 2, tolerance 2: 12 touches, 20 is 8 away, 5 is 7 inside.
    const FJJReviewPoseData Pose = R9aPose({ 12, 20, 25, 5, 5, 12, 20 });
    auto Run = [&](const TArray<FJJReviewBoxRule>& Rules, const FJJReviewPoseData& Data)
    {
        Warnings.Reset();
        return Evaluate(R9aResolved(R9aTargets(R9aFake, Boxes, Rules)), Data, {}, Warnings);
    };
    const TArray<FJJReviewCheckResult> Results = Run({ R9aRule(TEXT("상자"), TEXT("contact"), TEXT("+X")) }, Pose);
    if (TestEqual(TEXT("Three separate ranges"), Results.Num(), 3))
    {
        TestTrue(TEXT("Apart 1-2, peak 13"), Results[0].StartFrame == 1 && Results[0].EndFrame == 2 && Results[0].Measured == 13);
        TestEqual(TEXT("Apart message"), Results[0].Message, FString(TEXT("target=상자 +X 전체 떨어짐")));
        TestTrue(TEXT("Inside 3-4"), Results[1].StartFrame == 3 && Results[1].EndFrame == 4 && Results[1].Measured == 7);
        TestTrue(TEXT("Inside message"), Results[1].Message.EndsWith(TEXT("파고듦")));
        TestEqual(TEXT("Third range"), Results[2].StartFrame, 6);
    }
    const TArray<FJJReviewFinding> Findings = JJAnimReviewFindings::Group(Results);
    TestEqual(TEXT("Apart and inside are tracked separately"), Findings.Num(), 2);

    const auto Ranged = Run({ R9aRule(TEXT("상자"), TEXT("contact"), TEXT("+X"), TEXT("hand"), 5, 5) }, Pose);
    TestTrue(TEXT("Only the range is checked"), Ranged.Num() == 1 && Ranged[0].Status == TEXT("passed"));
    const auto Clipped = Run({ R9aRule(TEXT("상자"), TEXT("contact"), TEXT("+X"), TEXT("hand"), 5, 50) }, Pose);
    TestTrue(TEXT("Partly outside: checked with a warning"), Clipped.Num() == 1 && Clipped[0].StartFrame == 6 && Warnings.Num() == 1);
    const auto Outside = Run({ R9aRule(TEXT("상자"), TEXT("contact"), TEXT("+X"), TEXT("hand"), 40, 50) }, Pose);
    TestTrue(TEXT("Fully outside fails without a bone"),
        Outside.Num() == 1 && Outside[0].Status == TEXT("failed") && Outside[0].Bone.IsNone());
    const auto NoBone = Run({ R9aRule(TEXT("상자"), TEXT("avoid"), TEXT("any"), TEXT("missing")) }, Pose);
    TestTrue(TEXT("Missing bone fails without a bone"), NoBone.Num() == 1 && NoBone[0].Status == TEXT("failed") && NoBone[0].Bone.IsNone());
    TestEqual(TEXT("No rules, no rows"), Run({}, Pose).Num(), 0);

    FJJReviewSkippedCheck Skip;
    Skip.Check = TEXT("box_contact");
    Skip.Reason = TEXT("x");
    TestEqual(TEXT("Skipped check adds no rows here"), Evaluate(R9aResolved(R9aTargets(R9aFake, Boxes,
        { R9aRule(TEXT("상자"), TEXT("contact")) })), Pose, { Skip }, Warnings).Num(), 0);

    // Floor stays put, a bone anchor follows.
    const FJJReviewPoseData Moving = R9aPose({ 12, 112, 212 }, 100);
    TestEqual(TEXT("Floor box does not follow the root"),
        Run({ R9aRule(TEXT("상자"), TEXT("contact"), TEXT("+X")) }, Moving)[0].StartFrame, 1);
    FJJReviewBox Attached = Boxes[0];
    Attached.Anchor.Kind = TEXT("bone");
    Attached.Anchor.Socket = TEXT("root");
    const auto Followed = Evaluate(R9aResolved(R9aTargets(R9aFake, { Attached },
        { R9aRule(TEXT("상자"), TEXT("contact"), TEXT("+X")) })), Moving, {}, Warnings);
    TestTrue(TEXT("Bone box follows"), Followed.Num() == 1 && Followed[0].Status == TEXT("passed"));

    FJJReviewResolvedTargets Broken = R9aResolved(R9aTargets(R9aFake, { Attached },
        { R9aRule(TEXT("상자"), TEXT("contact")), R9aRule(TEXT("상자"), TEXT("avoid")) }));
    Broken.Boxes[0].Error = TEXT("Missing socket");
    const auto Unresolved = Evaluate(Broken, Moving, {}, Warnings);
    TestTrue(TEXT("Unresolved box fails every rule"), Unresolved.Num() == 2 && Unresolved[0].Bone.IsNone() && Unresolved[1].Bone.IsNone());
    TestEqual(TEXT("Unresolved box fails the review"), JJAnimReviewFindings::CheckStatus({}, Unresolved), FString(TEXT("failed")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9aValidateTest, "JJAnimReviewKit.R9a.ValidateAndJson", R9aTestFlags)

bool FJJAnimReviewR9aValidateTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewTargets;
    FString Error;
    const FJJReviewTargets Good = R9aTargets(R9aFake, { R9aBox(TEXT("Box"), FVector(1.0 / 3.0, UE_PI, -1.e-7)) },
        { R9aRule(TEXT("box"), TEXT("contact"), TEXT("+Z"), TEXT("hand"), 3, 9) });
    TestTrue(FString::Printf(TEXT("Valid (%s)"), *Error), ValidateTargets(Good, R9aFake, Error));
    TestFalse(TEXT("Another asset"), ValidateTargets(Good, TEXT("/Game/Other.Other"), Error));
    auto Rejects = [&](const TCHAR* Label, TFunctionRef<void(FJJReviewTargets&)> Change)
    {
        FJJReviewTargets Bad = Good;
        Change(Bad);
        TestFalse(Label, ValidateTargets(Bad, R9aFake, Error));
    };
    Rejects(TEXT("Empty name"), [](FJJReviewTargets& T) { T.Boxes[0].Name = TEXT(" "); T.Rules.Reset(); });
    Rejects(TEXT("Bar in name"), [](FJJReviewTargets& T) { T.Boxes[0].Name = TEXT("a|b"); T.Rules.Reset(); });
    Rejects(TEXT("Long name"), [](FJJReviewTargets& T) { T.Boxes[0].Name = FString::ChrN(41, TEXT('a')); T.Rules.Reset(); });
    Rejects(TEXT("Same name in another case"), [](FJJReviewTargets& T) { T.Boxes.Add(R9aBox(TEXT("BOX"), FVector::ZeroVector)); });
    Rejects(TEXT("Size below 1"), [](FJJReviewTargets& T) { T.Boxes[0].SizeCm.Y = 0.5; });
    Rejects(TEXT("Not a number"), [](FJJReviewTargets& T) { T.Boxes[0].LocationCm.X = NAN; });
    Rejects(TEXT("Bone anchor without a socket"), [](FJJReviewTargets& T) { T.Boxes[0].Anchor.Kind = TEXT("bone"); });
    Rejects(TEXT("Weapon anchor without a mesh"), [](FJJReviewTargets& T) { T.Boxes[0].Anchor.Kind = TEXT("weapon"); T.Boxes[0].Anchor.Socket = TEXT("hand"); });
    Rejects(TEXT("Rule for an unknown box"), [](FJJReviewTargets& T) { T.Rules[0].Box = TEXT("nope"); });
    Rejects(TEXT("Rule without bones"), [](FJJReviewTargets& T) { T.Rules[0].Bones.Reset(); });
    Rejects(TEXT("Half-open range"), [](FJJReviewTargets& T) { T.Rules[0].EndFrame = -1; });
    Rejects(TEXT("Reversed range"), [](FJJReviewTargets& T) { T.Rules[0].EndFrame = 1; });
    Rejects(TEXT("Duplicate rule"), [](FJJReviewTargets& T) { const FJJReviewBoxRule Copy = T.Rules[0]; T.Rules.Add(Copy); });

    FString Json;
    TestTrue(TEXT("Serializes"), JJAnimReviewModel::ToJson(Good, Json));
    FJJReviewTargets Loaded;
    TestTrue(FString::Printf(TEXT("Round trips (%s)"), *Error), JJAnimReviewModel::FromJson(Json, Loaded, Error));
    TestTrue(TEXT("Values compare equal after the round trip"), Equal(Good, Loaded));
    TestFalse(TEXT("Unknown field is rejected"), JJAnimReviewModel::FromJson(Json.Replace(TEXT("\"boxes\""), TEXT("\"x\": 1, \"boxes\"")), Loaded, Error));
    TestFalse(TEXT("Another version is rejected"), JJAnimReviewModel::FromJson(Json.Replace(TEXT("\"schemaVersion\": 2"), TEXT("\"schemaVersion\": 3")), Loaded, Error));

    FJJReviewClipInfo Clip;
    Clip.Asset = R9aFake;
    FJJReviewSkippedCheck Skip;
    Skip.Check = TEXT("box_inside");
    Skip.Reason = TEXT("x");
    Clip.SkipChecks = { Skip };
    TestTrue(TEXT("Box checks can be skipped per clip"), JJAnimReviewModel::ValidateClip(Clip, R9aFake, Error));
    TestFalse(TEXT("Box checks are not profile checks"), FJJReviewProfileSettings().Checks.Contains(TEXT("box_inside")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9aMarkdownTest, "JJAnimReviewKit.R9a.Markdown", R9aTestFlags)

bool FJJAnimReviewR9aMarkdownTest::RunTest(const FString& Parameters)
{
    FJJReviewTargets Targets = R9aTargets(R9aFake, { R9aBox(TEXT("상자"), FVector::ZeroVector), R9aBox(TEXT("칼끝"), FVector::ZeroVector) });
    Targets.Boxes[1].Anchor.Kind = TEXT("weapon");
    Targets.Boxes[1].Anchor.Socket = TEXT("hand_r");
    Targets.Boxes[1].Anchor.WeaponMesh = TEXT("/Game/W/SM_Sword.SM_Sword");
    Targets.Boxes[1].Anchor.WeaponSocket = TEXT("Tip");
    const FString Line = JJAnimReviewTargets::TargetLine(Targets);
    TestEqual(TEXT("Target line"), Line, FString(TEXT("대상: 상자(바닥), 칼끝(hand_r → SM_Sword.Tip)")));
    TestTrue(TEXT("No boxes, no line"), JJAnimReviewTargets::TargetLine(R9aTargets(R9aFake, {})).IsEmpty());

    FJJReviewBundle Bundle;
    Bundle.Asset = R9aFake;
    Bundle.Take = TEXT("take_1");
    Bundle.Clip.Sources = { TEXT("/Game/Src.Src") };
    TArray<FString> Warnings;
    Bundle.Checks = JJAnimReviewTargets::Evaluate(R9aResolved(R9aTargets(R9aFake, { R9aBox(TEXT("상자"), FVector::ZeroVector) },
        { R9aRule(TEXT("상자"), TEXT("contact"), TEXT("+X")) })), R9aPose({ 30, 30 }), {}, Warnings);
    Bundle.Findings = JJAnimReviewFindings::Group(Bundle.Checks);
    const TArray<FJJReviewFinding> Previous;
    FJJReviewBundle PreviousBundle;
    PreviousBundle.Take = TEXT("take_0");
    JJAnimReviewFindings::Compare(Bundle.Findings, {}, &Previous, &PreviousBundle, Bundle.Take);
    const FString Markdown = JJAnimReviewModel::MakeMarkdown(Bundle, Line);
    TestTrue(TEXT("Target line is present"), Markdown.Contains(Line));
    TestTrue(TEXT("Box finding names the box and face"), Markdown.Contains(TEXT("failed box_contact hand 상자 +X 전체 떨어짐")));
    TestTrue(TEXT("Box finding has no source part"), Markdown.Contains(TEXT("(직전 없음)")) && !Markdown.Contains(TEXT("(원본 없음")));
    TestEqual(TEXT("Without a target line the summary is unchanged"),
        JJAnimReviewModel::MakeMarkdown(Bundle), Markdown.Replace(*(Line + TEXT("\n")), TEXT("")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9aStoreTest, "JJAnimReviewKit.R9a.Store", R9aTestFlags)

bool FJJAnimReviewR9aStoreTest::RunTest(const FString& Parameters)
{
    const FString Output = TEXT("ClaudeTests_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Directory = R9aDirectory(Output, R9aFake);
    FString Error;
    {
        FJJAnimReviewStore Store;
        TestTrue(TEXT("Opens"), Store.Open(Output, R9aFake, Error));
        FJJReviewTargets Read;
        TestTrue(TEXT("Missing file reads as empty"), Store.ReadTargets(Read, Error) && Read.Boxes.IsEmpty() && Read.Asset == R9aFake);
        const FJJReviewTargets Targets = R9aTargets(R9aFake, { R9aBox(TEXT("b"), FVector(1, 2, 3)) });
        TestTrue(FString::Printf(TEXT("Saves without any review (%s)"), *Error), Store.SaveTargets(Targets, Error));
        TestTrue(TEXT("Reads back"), Store.ReadTargets(Read, Error) && JJAnimReviewTargets::Equal(Read, Targets));
        TestFalse(TEXT("No staging file left"), R9aExists(Directory / TEXT("targets.json.next")));

        IFileManager::Get().MakeDirectory(*Store.GetTakeDirectory(TEXT("take_1")), true);
        const FString Copy = Store.GetTakeDirectory(TEXT("take_1")) / TEXT("targets.json");
        TestTrue(TEXT("Take copy saves"), Store.SaveTargets(Targets, Error, TEXT("take_1")) && R9aExists(Copy));
        TestTrue(TEXT("Empty targets remove the old copy"),
            Store.SaveTargets(R9aTargets(R9aFake, {}), Error, TEXT("take_1")) && !R9aExists(Copy));
        TestFalse(TEXT("A take name cannot leave the asset folder"), Store.SaveTargets(Targets, Error, TEXT("../take_1")));

        FFileHelper::SaveStringToFile(TEXT("{broken"), *(Directory / TEXT("targets.json")));
        TestFalse(TEXT("Broken file is reported"), Store.ReadTargets(Read, Error));
        TestFalse(TEXT("Broken file is not overwritten"), Store.SaveTargets(Targets, Error));
        FString Kept;
        FFileHelper::LoadFileToString(Kept, *(Directory / TEXT("targets.json")));
        TestEqual(TEXT("Broken content preserved"), Kept, FString(TEXT("{broken")));
    }
    IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Directory), false, true);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9aRunTest, "JJAnimReviewKit.R9a.RunEndToEnd", R9aTestFlags)

bool FJJAnimReviewR9aRunTest::RunTest(const FString& Parameters)
{
    const FString Output = TEXT("ClaudeTests_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Directory = R9aDirectory(Output, R9aIdle);
    FString Error;
    FJJAnimReviewRequest Request;
    Request.Asset = R9aIdle;
    Request.Output = Output;
    auto Latest = [&](FJJReviewBundle& Bundle)
    {
        FJJAnimReviewStore Store;
        TArray<FJJReviewBundle> Takes;
        if (!Store.OpenReadOnly(Output, R9aIdle, Error) || !Store.ReadTakes(Takes, Error) || Takes.IsEmpty())
        {
            return false;
        }
        Bundle = Takes.Last();
        return true;
    };
    auto Place = [&](const FJJReviewTargets& Targets)
    {
        FJJAnimReviewStore Store;
        return Store.Open(Output, R9aIdle, Error) && Store.SaveTargets(Targets, Error);
    };
    auto IsBox = [](const FJJReviewCheckResult& Check)
    {
        return JJAnimReviewTargets::IsTargetCheck(Check.Check);
    };

    FJJAnimReviewResponse Response = JJAnimReviewService::Run(Request);
    FJJReviewBundle Bundle;
    if (!TestTrue(FString::Printf(TEXT("Plain review runs (%s)"), *Response.Error), Response.ExitCode != 2 && Latest(Bundle)))
    {
        IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Directory), false, true);
        return false;
    }
    const FString Take = Directory / Bundle.Take;
    TestFalse(TEXT("No boxes: no box rows"), Bundle.Checks.ContainsByPredicate(IsBox));
    TestFalse(TEXT("No boxes: no copy"), R9aExists(Take / TEXT("targets.json")));

    UAnimSequence* Animation = JJAnimReviewEngineCompat::LoadAnimation(R9aIdle, Error);
    TArray<double> Times;
    FJJReviewPoseData Pose;
    JJAnimReviewEngineCompat::GetSourceTimes(Animation, Times, Error);
    JJAnimReviewEngineCompat::Sample(Animation, Times, Pose, Error);
    const int32 Hand = Pose.BoneNames.IndexOfByKey(FName(TEXT("hand_r")));
    if (!TestTrue(TEXT("Engine clip has hand_r"), Hand != INDEX_NONE))
    {
        return false;
    }
    // A grip that touches the hand by construction, and a wall the hand starts inside.
    FJJReviewBox Grip = R9aBox(TEXT("grip"), FVector(12, 0, 0));
    Grip.Anchor.Kind = TEXT("bone");
    Grip.Anchor.Socket = TEXT("hand_r");
    const FJJReviewBox Wall = R9aBox(TEXT("wall"), Pose.Samples[0].ComponentTransforms[Hand].ToTransform().GetLocation(), FVector(60));
    FJJReviewTargets Targets = R9aTargets(R9aIdle, { Grip, Wall }, { R9aRule(TEXT("grip"), TEXT("contact"), TEXT("-X"), TEXT("hand_r")),
        R9aRule(TEXT("wall"), TEXT("avoid"), TEXT("any"), TEXT("hand_r")) });
    TestTrue(FString::Printf(TEXT("Boxes placed (%s)"), *Error), Place(Targets));
    Request.Sources = R9aWalk;
    Response = JJAnimReviewService::Run(Request);
    TestEqual(TEXT("A hand inside the wall fails the review"), Response.ExitCode, 1);
    TestTrue(TEXT("Latest reads"), Latest(Bundle));
    TestTrue(TEXT("Grip passes"), Bundle.Checks.ContainsByPredicate([](const FJJReviewCheckResult& Check)
    {
        return Check.Check == TEXT("box_contact") && Check.Status == TEXT("passed");
    }));
    const FJJReviewFinding* Inside = Bundle.Findings.FindByPredicate([](const FJJReviewFinding& Item)
    {
        return Item.Check == TEXT("box_inside");
    });
    TestTrue(TEXT("Wall finding is never folded into the source"), Inside && !Inside->bInSource && Inside->SourceMeasured < 0);
    TestTrue(TEXT("Take copy written"), R9aExists(Take / TEXT("targets.json")));
    FString Markdown;
    FFileHelper::LoadFileToString(Markdown, *(Take / TEXT("review.md")));
    TestTrue(TEXT("Summary names the boxes"), Markdown.Contains(TEXT("대상: grip(hand_r), wall(바닥)")));

    // A folder in the place of the copy makes only the copy fail.
    const FString Copy = Take / TEXT("targets.json");
    IFileManager::Get().Delete(*Copy);
    IFileManager::Get().MakeDirectory(*Copy);
    Response = JJAnimReviewService::Run(Request);
    auto IsCopyWarning = [](const FString& Warning)
    {
        return Warning.Contains(TEXT("Cannot save targets.json"));
    };
    TestEqual(TEXT("A failed copy does not stop the review"), Response.ExitCode, 1);
    TestTrue(TEXT("A failed copy is recorded in review.json"), Latest(Bundle) && Bundle.Warnings.ContainsByPredicate(IsCopyWarning));
    Markdown.Reset();
    FFileHelper::LoadFileToString(Markdown, *(Take / TEXT("review.md")));
    TestTrue(TEXT("A failed copy is recorded in review.md"), IsCopyWarning(Markdown));
    TestTrue(TEXT("The second save keeps the box line"), Markdown.Contains(TEXT("대상: grip(hand_r), wall(바닥)")));
    IFileManager::Get().DeleteDirectory(*Copy, false, true);

    Targets.Boxes[0].Anchor.Socket = TEXT("no_such_socket");
    Place(Targets);
    Response = JJAnimReviewService::Run(Request);
    TestTrue(TEXT("Missing socket is reported as a failure"), Latest(Bundle) && Bundle.Checks.ContainsByPredicate([](const FJJReviewCheckResult& Check)
    {
        return Check.Check == TEXT("box_contact") && Check.Status == TEXT("failed") && Check.Bone.IsNone();
    }));

    Place(R9aTargets(R9aIdle, {}));
    Response = JJAnimReviewService::Run(Request);
    TestTrue(TEXT("Emptied targets: rows and copy are gone"),
        Latest(Bundle) && !Bundle.Checks.ContainsByPredicate(IsBox) && !R9aExists(Take / TEXT("targets.json")));

    FString Before;
    FString After;
    FFileHelper::LoadFileToString(Before, *(Take / TEXT("review.json")));
    FFileHelper::SaveStringToFile(TEXT("{broken"), *(Directory / TEXT("targets.json")));
    Response = JJAnimReviewService::Run(Request);
    FFileHelper::LoadFileToString(After, *(Take / TEXT("review.json")));
    TestEqual(TEXT("Broken targets.json stops the review"), Response.ExitCode, 2);
    TestEqual(TEXT("The stored review is untouched"), After, Before);
    IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Directory), false, true);
    return true;
}

// Real panel in a real animation editor. Uses the default output folder, in folders this test creates and removes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9aPanelTest, "JJAnimReviewKit.R9a.PanelSaveUndoCancel", R9aTestFlags)

bool FJJAnimReviewR9aPanelTest::RunTest(const FString& Parameters)
{
    struct FSession
    {
        TStrongObjectPtr<UAnimSequence> Idle;
        TStrongObjectPtr<UAnimSequence> Walk;
        TWeakPtr<IAnimationEditor> Editor;
        TSharedPtr<SJJAnimReviewTargetPanel> Panel;
        FString Status;
        int32 Step = 0;
        int32 Wait = 0;
    };
    const FString IdleDirectory = R9aDirectory(FString(), R9aIdle);
    const FString WalkDirectory = R9aDirectory(FString(), R9aWalk);
    if (IFileManager::Get().DirectoryExists(*IdleDirectory) || IFileManager::Get().DirectoryExists(*WalkDirectory))
    {
        AddError(TEXT("Real review folders exist for the engine test clips; refusing to touch them."));
        return false;
    }
    FString Error;
    const TSharedRef<FSession> Session = MakeShared<FSession>();
    Session->Idle.Reset(JJAnimReviewEngineCompat::LoadAnimation(R9aIdle, Error));
    Session->Walk.Reset(JJAnimReviewEngineCompat::LoadAnimation(R9aWalk, Error));
    auto* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
    if (!TestTrue(TEXT("Clips and editor are available"), Session->Idle.IsValid() && Session->Walk.IsValid() && Subsystem))
    {
        return false;
    }
    FJJReviewTargets Empty = R9aTargets(R9aIdle, {});
    const FJJReviewTargets Start = R9aTargets(R9aIdle, { R9aBox(TEXT("b"), FVector(10, 0, 50)) });
    TestTrue(FString::Printf(TEXT("Start file saves (%s)"), *Error), JJAnimReviewService::SaveTargets(R9aIdle, Empty, Start, Error));
    TestTrue(TEXT("Animation editor opens"), Subsystem->OpenEditorForAsset(Session->Idle.Get()));
    if (IAssetEditorInstance* Instance = Subsystem->FindEditorForAsset(Session->Idle.Get(), false))
    {
        Session->Editor = StaticCastSharedRef<IAnimationEditor>(static_cast<IAnimationEditor*>(Instance)->AsShared());
    }

    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Session, IdleDirectory, WalkDirectory, Start]()
    {
        // Two frames between steps, so the deferred save has run.
        if (Session->Wait > 0)
        {
            --Session->Wait;
            return false;
        }
        Session->Wait = 3;
        FString Error;
        auto Disk = [&]()
        {
            FJJReviewTargets Value;
            return JJAnimReviewService::ReadTargets(R9aIdle, Value, Error) && Value.Boxes.Num() == 1 ? Value.Boxes[0].LocationCm.X : -999.0;
        };
        auto Move = [&](double X)
        {
            const bool bStarted = Session->Panel->StartDrag(true);
            Session->Panel->Drag(FVector(X, 0, 0), FRotator::ZeroRotator, FVector::ZeroVector);
            Session->Panel->EndDrag();
            return bStarted;
        };
        auto Near = [&](const TCHAR* Label, double Expected)
        {
            const double Actual = Disk();
            TestTrue(FString::Printf(TEXT("%s (disk %.3f, expected %.3f)"), Label, Actual, Expected), FMath::IsNearlyEqual(Actual, Expected, 0.01));
        };
        bool bFinish = !Session->Editor.IsValid();
        if (bFinish)
        {
            AddError(TEXT("Animation editor did not open"));
        }
        switch (bFinish ? -1 : Session->Step++)
        {
        case 0:
            SAssignNew(Session->Panel, SJJAnimReviewTargetPanel).Editor(Session->Editor)
                .Status([Session](const FString& Message)
                {
                    Session->Status = Message;
                });
            Session->Panel->Reload(false);
            TestEqual(TEXT("Saved box is loaded"), Session->Panel->BoxCount(), 1);
            break;
        case 1:
            TestTrue(TEXT("Drag starts"), Move(25));
            Near(TEXT("Nothing is written while the drag ends"), 10);
            break;
        case 2:
            Near(TEXT("Drag is saved on the next tick"), 35);
            GEditor->UndoTransaction();
            break;
        case 3:
            Near(TEXT("One undo restores the drag"), 10);
            GEditor->RedoTransaction();
            break;
        case 4:
        {
            Near(TEXT("Redo is saved"), 35);
            // Same order as the engine gizmo cancel: end first, then apply the open transaction and drop it.
            FScopedTransaction Transaction(FText::FromString(TEXT("R9a cancel")));
            Session->Panel->StartDrag(false);
            Session->Panel->Drag(FVector(500, 0, 0), FRotator::ZeroRotator, FVector::ZeroVector);
            Session->Panel->EndDrag();
            if (GUndo)
            {
                GUndo->Apply();
            }
            Transaction.Cancel();
            break;
        }
        case 5:
        {
            Near(TEXT("Cancelled drag is not saved"), 35);
            FTransform World;
            FVector Size;
            TestTrue(TEXT("Cancelled drag is not shown"), Session->Panel->GetWorldBox(0, World, Size) && World.GetLocation().X < 400);
            Move(5);
            Session->Panel->Drag(FVector(900, 0, 0), FRotator::ZeroRotator, FVector::ZeroVector);
            break;
        }
        case 6:
        {
            Near(TEXT("Movement outside a drag is ignored"), 40);
            FJJReviewTargets Current;
            JJAnimReviewService::ReadTargets(R9aIdle, Current, Error);
            FJJReviewTargets External = Current;
            External.Boxes[0].LocationCm.X = 70;
            TestTrue(TEXT("External edit saves"), JJAnimReviewService::SaveTargets(R9aIdle, Current, External, Error));
            Move(1);
            break;
        }
        case 7:
            Near(TEXT("An external edit is not overwritten"), 70);
            TestTrue(TEXT("The user is told to refresh: ") + Session->Status, Session->Status.Contains(TEXT("새로고침")));
            Session->Panel->Reload(false);
            Move(10);
            Session->Editor.Pin()->SetAnimationAsset(Session->Walk.Get());
            Session->Panel->AnimationChanged();
            Near(TEXT("Pending change goes to the clip it belongs to"), 80);
            TestEqual(TEXT("The other clip starts empty"), Session->Panel->BoxCount(), 0);
            GEditor->UndoTransaction();
            break;
        case 8:
            Near(TEXT("Undo while viewing another clip does not write the first"), 80);
            TestFalse(TEXT("Undo does not write the second either"), R9aExists(WalkDirectory / TEXT("targets.json")));
            Session->Editor.Pin()->SetAnimationAsset(Session->Idle.Get());
            Session->Panel->AnimationChanged();
            Move(10);
            Session->Panel->Close();
            Near(TEXT("Closing the tab saves the pending change"), 90);
            bFinish = true;
            break;
        default:
            bFinish = true;
            break;
        }
        if (!bFinish)
        {
            return false;
        }
        if (Session->Panel.IsValid())
        {
            Session->Panel->Close();
            Session->Panel.Reset();
        }
        if (auto* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
        {
            Editors->CloseAllEditorsForAsset(Session->Idle.Get());
            Editors->CloseAllEditorsForAsset(Session->Walk.Get());
        }
        IFileManager::Get().DeleteDirectory(*IdleDirectory, false, true);
        IFileManager::Get().DeleteDirectory(*WalkDirectory, false, true);
        return true;
    }));
    return true;
}

// Dragging a number field spreads its slider range over the field width (at least 100 px), so a huge range throws the box away.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9aNumberTest, "JJAnimReviewKit.R9a.PanelNumberFields", R9aTestFlags)

bool FJJAnimReviewR9aNumberTest::RunTest(const FString& Parameters)
{
    const FString Directory = R9aDirectory(FString(), R9aIdle);
    if (IFileManager::Get().DirectoryExists(*Directory))
    {
        AddError(TEXT("A real review folder exists for the engine test clip; refusing to touch it."));
        return false;
    }
    FString Error;
    const TStrongObjectPtr<UAnimSequence> Idle(JJAnimReviewEngineCompat::LoadAnimation(R9aIdle, Error));
    auto* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
    if (!TestTrue(TEXT("Clip and editor are available"), Idle.IsValid() && Subsystem))
    {
        return false;
    }
    const FJJReviewTargets Start = R9aTargets(R9aIdle, { R9aBox(TEXT("b"), FVector::ZeroVector) },
        { R9aRule(TEXT("b"), TEXT("contact"), TEXT("any"), TEXT("hand_r")) });
    JJAnimReviewService::SaveTargets(R9aIdle, R9aTargets(R9aIdle, {}), Start, Error);
    Subsystem->OpenEditorForAsset(Idle.Get());
    TArray<TSharedRef<SSpinBox<double>>> Fields;
    if (IAssetEditorInstance* Instance = Subsystem->FindEditorForAsset(Idle.Get(), false))
    {
        const TWeakPtr<IAnimationEditor> Editor = StaticCastSharedRef<IAnimationEditor>(static_cast<IAnimationEditor*>(Instance)->AsShared());
        TSharedRef<SJJAnimReviewTargetPanel> Panel = SNew(SJJAnimReviewTargetPanel).Editor(Editor);
        Panel->Reload(false);
        TFunction<void(const TSharedRef<SWidget>&)> Collect = [&](const TSharedRef<SWidget>& Widget)
        {
            if (Widget->GetType() == FName(TEXT("SSpinBox<double>")))
            {
                Fields.Add(StaticCastSharedRef<SSpinBox<double>>(Widget));
            }
            FChildren* Children = Widget->GetChildren();
            for (int32 Index = 0; Index < Children->Num(); ++Index)
            {
                Collect(Children->GetChildAt(Index));
            }
        };
        Collect(Panel);
        Panel->Close();
    }
    TestEqual(TEXT("Size, location, rotation, range, radius and tolerance fields"), Fields.Num(), 13);
    for (int32 Index = 0; Index < Fields.Num(); ++Index)
    {
        const double Min = Fields[Index]->GetMinSliderValue();
        const double Max = Fields[Index]->GetMaxSliderValue();
        const bool bUnlimited = Max >= 1.e300;
        TestTrue(FString::Printf(TEXT("Field %d: dragging is off or moves in usable steps (slider range %g to %g)"), Index, Min, Max),
            !Fields[Index]->GetEnableSlider() || bUnlimited || Max - Min <= 1000);
    }
    Fields.Reset();
    Subsystem->CloseAllEditorsForAsset(Idle.Get());
    IFileManager::Get().DeleteDirectory(*Directory, false, true);
    return true;
}

// Choosing the weapon anchor waits for a mesh; until then every other edit still saves.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9aWeaponTest, "JJAnimReviewKit.R9a.PanelWeaponPending", R9aTestFlags)

bool FJJAnimReviewR9aWeaponTest::RunTest(const FString& Parameters)
{
    const FString Directory = R9aDirectory(FString(), R9aIdle);
    if (IFileManager::Get().DirectoryExists(*Directory))
    {
        AddError(TEXT("A real review folder exists for the engine test clip; refusing to touch it."));
        return false;
    }
    FString Error;
    const FString MeshPath = TEXT("/Engine/EngineMeshes/Cube.Cube");
    const TStrongObjectPtr<UStaticMesh> Mesh(LoadObject<UStaticMesh>(nullptr, *MeshPath));
    const TStrongObjectPtr<UAnimSequence> Idle(JJAnimReviewEngineCompat::LoadAnimation(R9aIdle, Error));
    auto* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
    if (!TestTrue(TEXT("Clip, mesh and editor are available"), Idle.IsValid() && Mesh.IsValid() && Subsystem))
    {
        return false;
    }
    const FJJReviewTargets Start = R9aTargets(R9aIdle, { R9aBox(TEXT("b"), FVector(10, 0, 50)) });
    JJAnimReviewService::SaveTargets(R9aIdle, R9aTargets(R9aIdle, {}), Start, Error);
    Subsystem->OpenEditorForAsset(Idle.Get());
    if (IAssetEditorInstance* Instance = Subsystem->FindEditorForAsset(Idle.Get(), false))
    {
        const TWeakPtr<IAnimationEditor> Editor = StaticCastSharedRef<IAnimationEditor>(static_cast<IAnimationEditor*>(Instance)->AsShared());
        FString Status;
        auto Open = [&]()
        {
            TSharedRef<SJJAnimReviewTargetPanel> Panel = SNew(SJJAnimReviewTargetPanel).Editor(Editor)
                .SelectedBones([]()
                {
                    return TArray<FName>{ FName(TEXT("hand_r")) };
                })
                .Status([&Status](const FString& Message)
                {
                    Status = Message;
                });
            Panel->Reload(false);
            return Panel;
        };
        auto Find = [](const TSharedRef<SJJAnimReviewTargetPanel>& Panel, const TCHAR* Type)
        {
            TArray<TSharedRef<SWidget>> Found;
            R9aCollect(Panel, Type, Found);
            return Found;
        };
        auto Scroll = [&](const TSharedRef<SJJAnimReviewTargetPanel>& Panel) -> SScrollBox*
        {
            const auto Found = Find(Panel, TEXT("SScrollBox"));
            return Found.IsEmpty() ? nullptr : static_cast<SScrollBox*>(&Found[0].Get());
        };
        auto Disk = [&]()
        {
            FJJReviewTargets Value;
            JJAnimReviewService::ReadTargets(R9aIdle, Value, Error);
            return Value.Boxes.Num() == 1 ? Value.Boxes[0] : FJJReviewBox();
        };
        const TCHAR* Picker = TEXT("SObjectPropertyEntryBox");

        TSharedRef<SJJAnimReviewTargetPanel> Panel = Open();
        if (TestNotNull(TEXT("Details scroll exists"), Scroll(Panel)))
        {
            Scroll(Panel)->SetScrollOffset(50);
        }
        TestTrue(TEXT("Weapon anchor can be picked"), R9aPick(Panel, TEXT("무기 소켓")));
        TestTrue(TEXT("The user is told to pick a mesh: ") + Status, Status.Contains(TEXT("무기 메시를 고르면")));
        TestEqual(TEXT("Mesh picker is shown"), Find(Panel, Picker).Num(), 1);
        TestTrue(TEXT("Rebuilding keeps the scroll offset"), Scroll(Panel) && FMath::IsNearlyEqual(Scroll(Panel)->GetScrollOffset(), 50.f));
        TestTrue(TEXT("The box can still be dragged"), Panel->StartDrag(true));
        Panel->Drag(FVector(25, 0, 0), FRotator::ZeroRotator, FVector::ZeroVector);
        Panel->EndDrag();
        TestEqual(TEXT("The choice survives another edit"), Find(Panel, Picker).Num(), 1);
        Panel->Close();
        TestTrue(TEXT("An edit made while waiting is saved: ") + Status, FMath::IsNearlyEqual(Disk().LocationCm.X, 35.0, 0.01));
        TestEqual(TEXT("The waiting anchor itself is not saved"), Disk().Anchor.Kind, FString(TEXT("floor")));

        Panel = Open();
        TestTrue(TEXT("Reload starts at the top"), Scroll(Panel) && Scroll(Panel)->GetScrollOffset() == 0.f);
        R9aPick(Panel, TEXT("무기 소켓"));
        TestTrue(TEXT("Floor can be picked again"), R9aPick(Panel, TEXT("바닥")));
        TestEqual(TEXT("Going back removes the mesh picker"), Find(Panel, Picker).Num(), 0);

        FTransform Before;
        FTransform After;
        FVector Size;
        Panel->GetWorldBox(0, Before, Size);
        R9aPick(Panel, TEXT("무기 소켓"));
        const auto Pickers = Find(Panel, Picker);
        TArray<TSharedRef<SWidget>> Buttons;
        if (!Pickers.IsEmpty())
        {
            // The first tool button of the engine picker is "use selected asset".
            TArray<TSharedRef<SWidget>> Tools;
            R9aCollect(Pickers[0], TEXT("SPropertyEditorButton"), Tools);
            if (!Tools.IsEmpty())
            {
                R9aCollect(Tools[0], TEXT("SButton"), Buttons);
            }
        }
        if (TestFalse(TEXT("Picker has a use-selected button"), Buttons.IsEmpty()))
        {
            GEditor->GetSelectedObjects()->DeselectAll();
            GEditor->GetSelectedObjects()->Select(Mesh.Get());
            TestTrue(TEXT("The mesh is the selected asset"), GEditor->GetSelectedObjects()->GetTop(UObject::StaticClass()) == Mesh.Get());
            Status.Reset();
            {
                // Otherwise an open content browser replaces this selection with its own, empty one.
                const TGuardValue<FSimpleMulticastDelegate> NoSync(FEditorDelegates::LoadSelectedAssetsIfNeeded, FSimpleMulticastDelegate());
                static_cast<SButton&>(Buttons[0].Get()).SimulateClick();
            }
            GEditor->GetSelectedObjects()->DeselectAll();
        }
        TestTrue(TEXT("Picking the mesh is accepted: ") + Status, !Status.Contains(TEXT("무기 메시를 고르면")));
        TestTrue(TEXT("The box stays where it was"), Panel->GetWorldBox(0, After, Size) && After.Equals(Before, 0.05));
        Panel->Close();
        TestEqual(TEXT("With a mesh the weapon anchor is saved: ") + Status, Disk().Anchor.Kind, FString(TEXT("weapon")));
        TestEqual(TEXT("Mesh is saved"), Disk().Anchor.WeaponMesh, MeshPath);
        TestEqual(TEXT("Weapon hangs on the selected bone"), Disk().Anchor.Socket, FName(TEXT("hand_r")));
    }
    else
    {
        AddError(TEXT("Animation editor did not open"));
    }
    Subsystem->CloseAllEditorsForAsset(Idle.Get());
    IFileManager::Get().DeleteDirectory(*Directory, false, true);
    return true;
}

#endif
