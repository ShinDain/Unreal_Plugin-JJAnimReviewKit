#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Components/LineBatchComponent.h"
#include "Editor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "IAnimationEditor.h"
#include "IPersonaToolkit.h"
#include "JJAnimReviewComparison.h"
#include "JJAnimReviewEngineCompat.h"
#include "JJAnimReviewFindings.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewService.h"
#include "JJAnimReviewStore.h"
#include "JJAnimReviewTargetPanel.h"
#include "JJAnimReviewTargets.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"

namespace JJAnimReviewKitR9bTestsPrivate
{
    constexpr EAutomationTestFlags R9bTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

    const FString R9bFake = TEXT("/Game/ClaudeTest/Fake.Fake");
    const FString R9bIdle = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Idle.Tutorial_Idle");
    const FString R9bWalk = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Walk_Fwd.Tutorial_Walk_Fwd");
    const FString R9bCube = TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube");

    struct FR9bMenu : public SMenuAnchor
    {
        static TSharedPtr<SWidget> Content(SMenuAnchor& Anchor)
        {
            return Anchor.*(&FR9bMenu::MenuContent);
        }
    };

    void R9bCollect(const TSharedRef<SWidget>& Widget, const TCHAR* Type, TArray<TSharedRef<SWidget>>& Found)
    {
        if (Widget->GetType() == FName(Type))
        {
            Found.Add(Widget);
        }
        FChildren* Children = Widget->GetChildren();
        for (int32 Index = 0; Index < Children->Num(); ++Index)
        {
            R9bCollect(Children->GetChildAt(Index), Type, Found);
        }
    }

    bool R9bClickIn(const TSharedRef<SWidget>& Root, const FString& Label)
    {
        TArray<TSharedRef<SWidget>> Buttons;
        R9bCollect(Root, TEXT("SButton"), Buttons);
        for (const TSharedRef<SWidget>& Button : Buttons)
        {
            TArray<TSharedRef<SWidget>> Texts;
            R9bCollect(Button, TEXT("STextBlock"), Texts);
            if (!Texts.IsEmpty() && static_cast<STextBlock&>(Texts[0].Get()).GetText().ToString() == Label)
            {
                static_cast<SButton&>(Button.Get()).SimulateClick();
                return true;
            }
        }
        return false;
    }

    bool R9bPick(const TSharedRef<SWidget>& Panel, const FString& Option)
    {
        TArray<TSharedRef<SWidget>> Combos;
        R9bCollect(Panel, TEXT("SComboButton"), Combos);
        for (const TSharedRef<SWidget>& Combo : Combos)
        {
            const TSharedPtr<SWidget> Menu = FR9bMenu::Content(static_cast<SComboButton&>(Combo.Get()));
            if (Menu.IsValid() && R9bClickIn(Menu.ToSharedRef(), Option))
            {
                return true;
            }
        }
        return false;
    }

    // Root and hand per frame, 30 fps, component space.
    FJJReviewPoseData R9bPose(const TArray<FTransform>& Roots, const TArray<FTransform>& Hands)
    {
        FJJReviewPoseData Pose;
        Pose.BoneNames = { TEXT("root"), TEXT("hand") };
        Pose.ParentIndices = { -1, 0 };
        for (int32 Frame = 0; Frame < Roots.Num(); ++Frame)
        {
            FJJReviewPoseSample& Sample = Pose.Samples.AddDefaulted_GetRef();
            Sample.SourceFrame = Frame;
            Sample.TimeSeconds = Frame / 30.0;
            Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(Roots[Frame]));
            Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(Hands[Frame]));
            Sample.RootMotion = FJJReviewTransform::FromTransform(FTransform::Identity);
        }
        Pose.DurationSeconds = (Roots.Num() - 1) / 30.0;
        return Pose;
    }

    FJJReviewPoseData R9bHand(const TArray<double>& X)
    {
        TArray<FTransform> Roots;
        TArray<FTransform> Hands;
        for (double Value : X)
        {
            Roots.Add(FTransform::Identity);
            Hands.Add(FTransform(FVector(Value, 0, 0)));
        }
        return R9bPose(Roots, Hands);
    }

    FJJReviewPartner R9bPartner(const FString& Name, const TCHAR* Align = TEXT("offset"), const FVector& Location = FVector::ZeroVector,
        const FVector& Rotation = FVector::ZeroVector)
    {
        FJJReviewPartner Partner;
        Partner.Name = Name;
        Partner.Align = Align;
        Partner.Socket = Partner.Align == TEXT("offset") ? NAME_None : FName(TEXT("hand"));
        Partner.LocationCm = JJAnimReviewTargets::Vector(Location);
        Partner.RotationDegrees = JJAnimReviewTargets::Vector(Rotation);
        return Partner;
    }

    FJJReviewResolvedPartner R9bResolved(const FJJReviewPartner& Partner, const FJJReviewPoseData& Pose,
        const FJJReviewRootPolicy& Policy = FJJReviewRootPolicy())
    {
        auto Data = MakeShared<FJJReviewPartnerPose>();
        Data->Pose = Pose;
        Data->RootPolicy = Policy;
        FJJReviewResolvedPartner Result;
        Result.Partner = Partner;
        Result.Data = Data;
        Result.Bone = Partner.Socket;
        return Result;
    }

    FJJReviewDistanceRule R9bRule(const FString& Partner, double Max = 5, int32 Start = -1, int32 End = -1,
        const TCHAR* Mine = TEXT("hand"), const TCHAR* Theirs = TEXT("hand"))
    {
        FJJReviewDistanceRule Rule;
        Rule.Partner = Partner;
        Rule.MyBone = Mine;
        Rule.PartnerBone = Theirs;
        Rule.MaxCm = Max;
        Rule.StartFrame = Start;
        Rule.EndFrame = End;
        return Rule;
    }

    FJJReviewBox R9bBox(const FString& Name, const FVector& Location = FVector::ZeroVector)
    {
        FJJReviewBox Box;
        Box.Name = Name;
        Box.LocationCm = JJAnimReviewTargets::Vector(Location);
        Box.SizeCm = JJAnimReviewTargets::Vector(FVector(20));
        return Box;
    }

    FJJReviewBoxRule R9bAvoid(const FString& Box, const TCHAR* Bone = TEXT("hand"))
    {
        FJJReviewBoxRule Rule;
        Rule.Box = Box;
        Rule.Kind = TEXT("avoid");
        Rule.Face = TEXT("any");
        Rule.Bones = { FName(Bone) };
        return Rule;
    }

    FString R9bDirectory(const FString& Output, const FString& Asset)
    {
        FString Root;
        FString Error;
        FJJAnimReviewStore::ResolveOutputRoot(Output, Root, Error);
        return Root / JJAnimReviewModel::AssetDirectoryKey(Asset);
    }
}

using namespace JJAnimReviewKitR9bTestsPrivate;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9bSceneTest, "JJAnimReviewKit.R9b.Scene", R9bTestFlags)

bool FJJAnimReviewR9bSceneTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewTargets;
    const FTransform Socket(FRotator(20, 50, -30), FVector(40, -10, 120));
    const FTransform Basis(FRotator(0, 35, 0), FVector(5, 6, 0));

    // Expected values are built from the game rule itself: capsule on the socket, then the mesh inside the capsule.
    FJJReviewPartner Partner = R9bPartner(TEXT("p"), TEXT("attach_me"), FVector(7.9, -118, 3), FVector(10, 20, 30));
    Partner.MeshLocationCm.Z = -88;
    Partner.MeshRotationDegrees.Z = -90;
    const FTransform Mesh(FRotator(0, -90, 0), FVector(0, 0, -88));
    const FTransform Relative(FRotator(20, 30, 10), FVector(7.9, -118, 3));
    TestTrue(TEXT("Following the rotation"), Attach(Partner, Socket, Basis).Equals(Mesh * (Relative * Socket), 1.e-3));
    Partner.bPositionOnly = true;
    const FTransform Upright(Basis.GetRotation() * Relative.GetRotation(), Socket.TransformPosition(FVector(7.9, -118, 3)));
    TestTrue(TEXT("Position only keeps the partner's facing"), Attach(Partner, Socket, Basis).Equals(Mesh * Upright, 1.e-3));

    for (bool bPositionOnly : { false, true })
    {
        for (double Scale : { 1.0, 1.5 })
        {
            FTransform Scaled = Socket;
            Scaled.SetScale3D(FVector(Scale));
            const FTransform Wanted(FRotator(-15, 80, 5), FVector(-30, 200, 44));
            FJJReviewPartner Solved = Partner;
            Solved.bPositionOnly = bPositionOnly;
            SolveAttachment(Solved, Wanted, Scaled, Basis);
            const FTransform Back = Attach(Solved, Scaled, Basis);
            TestTrue(FString::Printf(TEXT("Dragging back gives the same place (position only %d, scale %.1f)"), bPositionOnly, Scale),
                Back.Equals(Wanted, 0.01));
            TestTrue(TEXT("The capsule to mesh values are not touched"), Solved.MeshLocationCm.Z == -88 && Solved.MeshRotationDegrees.Z == -90);
        }
    }

    // Me on the partner's moving hand, my own root travels 100 per frame.
    const TArray<FTransform> Travel = { FTransform::Identity, FTransform(FVector(100, 0, 0)), FTransform(FVector(200, 0, 0)) };
    const TArray<FTransform> MyHands = { FTransform(FVector(10, 0, 0)), FTransform(FVector(110, 0, 0)), FTransform(FVector(210, 0, 0)) };
    const FJJReviewPoseData Mine = R9bPose(Travel, MyHands);
    const FJJReviewPoseData Theirs = R9bHand({ 0, 30, 60 });
    FJJReviewResolvedTargets Targets;
    Targets.Partners = { R9bResolved(R9bPartner(TEXT("host"), TEXT("attach_me")), Theirs), R9bResolved(R9bPartner(TEXT("side"), TEXT("offset"), FVector(0, 50, 0)), Theirs) };
    FJJReviewSceneFrame Frame = SceneFrame(Targets, Mine, Mine.Samples[2]);
    TestTrue(TEXT("I follow the host's hand"), Frame.bValid && Frame.MyComponent.GetLocation().Equals(FVector(60, 0, 0), 1.e-6));
    TestTrue(TEXT("The host stands at the scene origin"), Frame.Partners[0].Component.Equals(FTransform::Identity));
    TestTrue(TEXT("Another partner keeps its own offset"), Frame.Partners[1].Component.GetLocation().Equals(FVector(0, 50, 0)));
    TestTrue(TEXT("Without root motion settings my root is kept"), Frame.MyPose.ComponentTransforms[1].ToTransform().GetLocation().X == 210);
    Targets.MyRootPolicy.Mode = EJJReviewRootLock::FirstFrame;
    Frame = SceneFrame(Targets, Mine, Mine.Samples[2]);
    TestTrue(TEXT("Attached: my root stays on its first frame"), FMath::IsNearlyEqual(Frame.MyPose.ComponentTransforms[1].ToTransform().GetLocation().X, 10.0, 1.e-6));

    // Partner on my hand: its root is locked, mine is not.
    FJJReviewRootPolicy Lock;
    Lock.Mode = EJJReviewRootLock::Zero;
    Targets.Partners = { R9bResolved(R9bPartner(TEXT("held"), TEXT("attach_to_me")), Mine, Lock) };
    Frame = SceneFrame(Targets, Mine, Mine.Samples[1]);
    TestTrue(TEXT("The partner sits on my hand"), Frame.Partners[0].Component.GetLocation().Equals(FVector(110, 0, 0), 1.e-6));
    TestTrue(TEXT("Its root travel is dropped"), FMath::IsNearlyEqual(Frame.Partners[0].Bones[1].GetLocation().X, 10.0, 1.e-6));

    FJJReviewPartner Late = R9bPartner(TEXT("late"));
    Late.StartOffsetSeconds = 1.0 / 30.0;
    Targets.Partners = { R9bResolved(Late, Theirs) };
    TestEqual(TEXT("Before it starts: first pose"), SceneFrame(Targets, Mine, Mine.Samples[0]).Partners[0].Bones[1].GetLocation().X, 0.0);
    TestTrue(TEXT("A later start shifts the pose"), FMath::IsNearlyEqual(SceneFrame(Targets, Mine, Mine.Samples[2]).Partners[0].Bones[1].GetLocation().X, 30.0, 1.e-6));
    Targets.Partners[0].Partner.StartOffsetSeconds = -5;
    TestTrue(TEXT("After the end: last pose"), FMath::IsNearlyEqual(SceneFrame(Targets, Mine, Mine.Samples[0]).Partners[0].Bones[1].GetLocation().X, 60.0, 1.e-6));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9bDistanceTest, "JJAnimReviewKit.R9b.Distance", R9bTestFlags)

bool FJJAnimReviewR9bDistanceTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewTargets;
    TArray<FString> Warnings;
    const FJJReviewPoseData Mine = R9bHand({ 0, 6, 20, 3, 9 });
    const FJJReviewPoseData Still = R9bHand({ 0, 0, 0, 0, 0 });
    FJJReviewResolvedTargets Targets;
    Targets.Partners = { R9bResolved(R9bPartner(TEXT("적")), Still) };
    auto Run = [&](const TArray<FJJReviewDistanceRule>& Rules)
    {
        Warnings.Reset();
        Targets.DistanceRules = Rules;
        return Evaluate(Targets, Mine, {}, Warnings);
    };
    auto OneBlankFailure = [](const TArray<FJJReviewCheckResult>& Rows)
    {
        return Rows.Num() == 1 && Rows[0].Status == TEXT("failed") && Rows[0].Bone.IsNone();
    };
    TArray<FJJReviewCheckResult> Rows = Run({ R9bRule(TEXT("적")) });
    if (TestEqual(TEXT("Two separate ranges"), Rows.Num(), 2))
    {
        TestTrue(TEXT("1-2 with the largest distance"), Rows[0].StartFrame == 1 && Rows[0].EndFrame == 2 && FMath::IsNearlyEqual(Rows[0].Measured, 20.0));
        TestTrue(TEXT("Row fields"), Rows[0].Check == TEXT("partner_distance") && Rows[0].Bone == TEXT("hand") && Rows[0].Unit == TEXT("cm") && Rows[0].Threshold == 5);
        TestEqual(TEXT("Message"), Rows[0].Message, FString(TEXT("target=적 hand 전체 멀어짐")));
    }
    Rows = Run({ R9bRule(TEXT("적"), 5, 3, 3) });
    TestTrue(TEXT("Only the range is checked"), Rows.Num() == 1 && Rows[0].Status == TEXT("passed"));
    Rows = Run({ R9bRule(TEXT("적"), 5, 4, 40) });
    TestTrue(TEXT("Partly outside: checked with a warning"), Rows.Num() == 1 && Rows[0].StartFrame == 4 && Warnings.Num() == 1);
    TestTrue(TEXT("Fully outside fails"), OneBlankFailure(Run({ R9bRule(TEXT("적"), 5, 30, 40) })));
    Rows = Run({ R9bRule(TEXT("적"), 100, -1, -1, TEXT("no_mine")) });
    TestTrue(TEXT("My missing bone fails and is named"), OneBlankFailure(Rows) && Rows[0].Message.Contains(TEXT("no_mine")));
    Rows = Run({ R9bRule(TEXT("적"), 100, -1, -1, TEXT("hand"), TEXT("no_theirs")) });
    TestTrue(TEXT("Their missing bone fails and is named"), OneBlankFailure(Rows) && Rows[0].Message.Contains(TEXT("no_theirs")));

    FJJReviewSkippedCheck Skip;
    Skip.Check = TEXT("partner_distance");
    Skip.Reason = TEXT("x");
    TestEqual(TEXT("Skipped check adds no rows here"), Evaluate(Targets, Mine, { Skip }, Warnings).Num(), 0);

    // A box on the partner's hand moves with it.
    FJJReviewResolvedBox Box;
    Box.Box = R9bBox(TEXT("손잡이"));
    Box.Box.Anchor.Kind = TEXT("partner");
    Box.Box.Anchor.Partner = TEXT("적");
    Box.Box.Anchor.Socket = TEXT("hand");
    Box.Bone = TEXT("hand");
    Targets.Boxes = { Box };
    Targets.Rules = { R9bAvoid(TEXT("손잡이")) };
    Targets.Partners = { R9bResolved(R9bPartner(TEXT("적")), R9bHand({ 0, 106, 120, 103, 109 })) };
    Rows = Run({});
    TestTrue(TEXT("Only the frame where the hands meet is inside"), Rows.Num() == 1 && Rows[0].Status == TEXT("failed") && Rows[0].StartFrame == 0 && Rows[0].EndFrame == 0);

    // A partner that cannot be loaded never passes quietly.
    Targets.Partners[0].Error = TEXT("Missing AnimSequence: x");
    Targets.Boxes[0].Error = TEXT("Unresolved partner: 적");
    Rows = Run({ R9bRule(TEXT("적"), 1000) });
    TestTrue(TEXT("Unresolved partner fails both rules"), Rows.Num() == 2 && Rows[0].Status == TEXT("failed") && Rows[1].Status == TEXT("failed") && Rows[0].Bone.IsNone() && Rows[1].Bone.IsNone());
    Targets.Rules.Reset();
    Rows = Run({});
    TestTrue(TEXT("Unused: one warning, no rows"), Rows.IsEmpty() && Warnings.Num() == 1);

    // Attached to an unresolved partner: my own floor box cannot be judged either.
    Targets.Partners = { R9bResolved(R9bPartner(TEXT("적"), TEXT("attach_me")), Still) };
    Targets.Partners[0].Error = TEXT("Missing attachment socket or bone: hand");
    FJJReviewResolvedBox Floor;
    Floor.Box = R9bBox(TEXT("바닥상자"), FVector(1000, 0, 0));
    Targets.Boxes = { Floor };
    Targets.Rules = { R9bAvoid(TEXT("바닥상자")) };
    TestTrue(TEXT("Unresolved host fails a floor box rule"), OneBlankFailure(Run({})));

    // Same measurements feed grouping and are never compared with a source.
    Targets = FJJReviewResolvedTargets();
    Targets.Partners = { R9bResolved(R9bPartner(TEXT("a")), Still), R9bResolved(R9bPartner(TEXT("b"), TEXT("offset"), FVector(0, 500, 0)), Still) };
    const auto Findings = JJAnimReviewFindings::Group(Run({ R9bRule(TEXT("a")), R9bRule(TEXT("b")) }));
    TestEqual(TEXT("Each partner is tracked separately"), Findings.Num(), 2);
    TestTrue(TEXT("It is a target check"), IsTargetCheck(TEXT("partner_distance")));

    // Cost of a long clip with many bones. The number is reported, only an unusable time fails.
    FJJReviewPoseData Long;
    for (int32 Bone = 0; Bone < 90; ++Bone)
    {
        Long.BoneNames.Add(FName(*FString::Printf(TEXT("bone_%d"), Bone)));
        Long.ParentIndices.Add(Bone - 1);
    }
    for (int32 Index = 0; Index < 300; ++Index)
    {
        FJJReviewPoseSample& Sample = Long.Samples.AddDefaulted_GetRef();
        Sample.SourceFrame = Index;
        Sample.TimeSeconds = Index / 30.0;
        Sample.ComponentTransforms.Init(FJJReviewTransform::FromTransform(FTransform::Identity), 90);
    }
    Long.DurationSeconds = 299 / 30.0;
    Targets.Partners = { R9bResolved(R9bPartner(TEXT("a")), Long) };
    TArray<FJJReviewDistanceRule> Many;
    for (int32 Index = 0; Index < 6; ++Index)
    {
        Many.Add(R9bRule(TEXT("a"), 5, -1, -1, *FString::Printf(TEXT("bone_%d"), Index), TEXT("bone_5")));
    }
    Targets.DistanceRules = Many;
    const double Start = FPlatformTime::Seconds();
    Evaluate(Targets, Long, {}, Warnings);
    const double Seconds = FPlatformTime::Seconds() - Start;
    AddInfo(FString::Printf(TEXT("R9b cost: 300 frames, 90 bones, 6 rules = %.3f s"), Seconds));
    TestTrue(TEXT("A ten second clip is usable"), Seconds < 5.0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9bValidateTest, "JJAnimReviewKit.R9b.ValidateAndJson", R9bTestFlags)

bool FJJAnimReviewR9bValidateTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewTargets;
    FString Error;
    FJJReviewTargets Good;
    Good.Asset = R9bFake;
    Good.Boxes = { R9bBox(TEXT("Box")) };
    Good.Boxes[0].Anchor.Kind = TEXT("partner");
    Good.Boxes[0].Anchor.Partner = TEXT("Enemy");
    Good.Boxes[0].Anchor.Socket = TEXT("hand");
    Good.Partners = { R9bPartner(TEXT("Enemy"), TEXT("attach_me"), FVector(1.0 / 3.0, 2, 3)), R9bPartner(TEXT("Second")) };
    Good.DistanceRules = { R9bRule(TEXT("Enemy"), 5, 0, 10), R9bRule(TEXT("Enemy"), 5, 11, 20) };
    TestTrue(FString::Printf(TEXT("Valid (%s)"), *Error), ValidateTargets(Good, R9bFake, Error));
    auto Rejects = [&](const TCHAR* Label, TFunctionRef<void(FJJReviewTargets&)> Change)
    {
        FJJReviewTargets Bad = Good;
        Change(Bad);
        TestFalse(Label, ValidateTargets(Bad, R9bFake, Error));
    };
    Rejects(TEXT("Box and partner share a name"), [](FJJReviewTargets& T) { T.Partners[1].Name = TEXT("BOX"); });
    Rejects(TEXT("Partner names differ only in case"), [](FJJReviewTargets& T) { T.Partners[1].Name = TEXT("ENEMY"); });
    Rejects(TEXT("Empty partner name"), [](FJJReviewTargets& T) { T.Partners[1].Name = TEXT(" "); });
    Rejects(TEXT("Unknown alignment"), [](FJJReviewTargets& T) { T.Partners[1].Align = TEXT("other"); });
    Rejects(TEXT("Attach without a socket"), [](FJJReviewTargets& T) { T.Partners[0].Socket = NAME_None; });
    Rejects(TEXT("Two hosts"), [](FJJReviewTargets& T) { T.Partners[1] = R9bPartner(TEXT("Second"), TEXT("attach_me")); });
    Rejects(TEXT("Start offset out of range"), [](FJJReviewTargets& T) { T.Partners[1].StartOffsetSeconds = 601; });
    Rejects(TEXT("Mesh offset is not a number"), [](FJJReviewTargets& T) { T.Partners[1].MeshLocationCm.Z = NAN; });
    Rejects(TEXT("Box on an unknown partner"), [](FJJReviewTargets& T) { T.Boxes[0].Anchor.Partner = TEXT("nobody"); });
    Rejects(TEXT("Rule on an unknown partner"), [](FJJReviewTargets& T) { T.DistanceRules[0].Partner = TEXT("nobody"); });
    Rejects(TEXT("Rule without a bone"), [](FJJReviewTargets& T) { T.DistanceRules[0].PartnerBone = NAME_None; });
    Rejects(TEXT("Distance out of range"), [](FJJReviewTargets& T) { T.DistanceRules[0].MaxCm = 1001; });
    Rejects(TEXT("Half-open range"), [](FJJReviewTargets& T) { T.DistanceRules[0].EndFrame = -1; });
    Rejects(TEXT("Overlapping ranges"), [](FJJReviewTargets& T) { T.DistanceRules[1].StartFrame = 10; });

    FString Json;
    FJJReviewTargets Loaded;
    TestTrue(TEXT("Round trips"), JJAnimReviewModel::ToJson(Good, Json) && JJAnimReviewModel::FromJson(Json, Loaded, Error) && Equal(Good, Loaded));

    // A file written before partners existed.
    FJJReviewTargets Old;
    Old.Asset = R9bFake;
    Old.Boxes = { R9bBox(TEXT("Box"), FVector(1, 2, 3)) };
    Old.Rules = { R9bAvoid(TEXT("Box")) };
    JJAnimReviewModel::ToJson(Old, Json);
    auto Rewrite = [&](TFunctionRef<void(FJsonObject&, FJsonObject&)> Change)
    {
        TSharedPtr<FJsonObject> Object;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        FJsonObject& Anchor = *Object->GetArrayField(TEXT("boxes"))[0]->AsObject()->GetObjectField(TEXT("anchor"));
        Object->SetNumberField(TEXT("schemaVersion"), 1);
        Object->RemoveField(TEXT("partners"));
        Object->RemoveField(TEXT("distanceRules"));
        Anchor.RemoveField(TEXT("partner"));
        Change(*Object, Anchor);
        FString Text;
        FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
        return Text;
    };
    const FString First = Rewrite([](FJsonObject&, FJsonObject&) {});
    TestTrue(FString::Printf(TEXT("Version 1 reads (%s)"), *Error), JJAnimReviewModel::FromJson(First, Loaded, Error) && Equal(Old, Loaded) && Loaded.SchemaVersion == 2);
    TestFalse(TEXT("Version 1 with partners is rejected"), JJAnimReviewModel::FromJson(
        Rewrite([](FJsonObject& Root, FJsonObject&) { Root.SetArrayField(TEXT("partners"), {}); }), Loaded, Error));
    TestFalse(TEXT("Version 1 with a partner anchor is rejected"), JJAnimReviewModel::FromJson(
        Rewrite([](FJsonObject&, FJsonObject& Anchor) { Anchor.SetStringField(TEXT("partner"), TEXT("")); }), Loaded, Error));
    TestFalse(TEXT("Version 1 with another unknown field is rejected"), JJAnimReviewModel::FromJson(
        Rewrite([](FJsonObject& Root, FJsonObject&) { Root.SetNumberField(TEXT("x"), 1); }), Loaded, Error));

    const FString Output = TEXT("ClaudeTests_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Path = R9bDirectory(Output, R9bFake) / TEXT("targets.json");
    {
        FJJAnimReviewStore Store;
        TestTrue(TEXT("Opens"), Store.Open(Output, R9bFake, Error));
        FFileHelper::SaveStringToFile(First, *Path);
        FString After;
        TestTrue(TEXT("Store reads version 1"), Store.ReadTargets(Loaded, Error) && Equal(Old, Loaded));
        FFileHelper::LoadFileToString(After, *Path);
        TestEqual(TEXT("Reading does not rewrite the file"), After, First);
        TestTrue(TEXT("Saving writes version 2"), Store.SaveTargets(Loaded, Error) && FFileHelper::LoadFileToString(After, *Path) && After.Contains(TEXT("\"schemaVersion\": 2")));
    }
    IFileManager::Get().DeleteDirectory(*FPaths::GetPath(FPaths::GetPath(Path)), false, true);

    FJJReviewTargets Line;
    Line.Boxes = { R9bBox(TEXT("상자")), Good.Boxes[0] };
    Line.Partners = { R9bPartner(TEXT("적")), R9bPartner(TEXT("보스"), TEXT("attach_me")), R9bPartner(TEXT("짐"), TEXT("attach_to_me")) };
    Line.Partners[0].Animation = TEXT("/Game/A/AS_X.AS_X");
    Line.Partners[1].bPositionOnly = true;
    TestEqual(TEXT("Target line"), TargetLine(Line),
        FString(TEXT("대상: 상자(바닥), Box(Enemy.hand), 적(AS_X, 시작 위치), 보스(기본 자세, 나를 hand에 붙임, 위치만), 짐(기본 자세, 내 hand에 붙음)")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9bRunTest, "JJAnimReviewKit.R9b.RunEndToEnd", R9bTestFlags)

bool FJJAnimReviewR9bRunTest::RunTest(const FString& Parameters)
{
    const FString Output = TEXT("ClaudeTests_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Directory = R9bDirectory(Output, R9bIdle);
    FString Error;
    FJJAnimReviewRequest Request;
    Request.Asset = R9bIdle;
    Request.Output = Output;
    Request.Sources = R9bWalk;
    FJJReviewBundle Bundle;
    auto Run = [&](const FJJReviewTargets& Targets)
    {
        {
            FJJAnimReviewStore Store;
            TestTrue(FString::Printf(TEXT("Targets saved (%s)"), *Error), Store.Open(Output, R9bIdle, Error) && Store.SaveTargets(Targets, Error));
        }
        const FJJAnimReviewResponse Response = JJAnimReviewService::Run(Request);
        FJJAnimReviewStore Store;
        TArray<FJJReviewBundle> Takes;
        if (Store.OpenReadOnly(Output, R9bIdle, Error) && Store.ReadTakes(Takes, Error) && !Takes.IsEmpty())
        {
            Bundle = Takes.Last();
        }
        return Response.ExitCode;
    };
    auto Status = [&](const TCHAR* Check)
    {
        TSet<FString> Found;
        for (const FJJReviewCheckResult& Row : Bundle.Checks)
        {
            if (Row.Check == Check)
            {
                Found.Add(Row.Status);
            }
        }
        return FString::Join(Found, TEXT(","));
    };
    auto Text = [&](const FString& Path)
    {
        FString Value;
        FFileHelper::LoadFileToString(Value, *Path);
        return Value;
    };

    FJJReviewTargets Targets;
    Targets.Asset = R9bIdle;
    Run(Targets);
    const FString Take = Directory / Bundle.Take;
    TestFalse(TEXT("Alone: feet are checked"), Status(TEXT("foot_sliding")).Contains(TEXT("skipped")));

    // Same clip as the partner, 100 cm to the side: every bone is exactly 100 apart.
    FJJReviewPartner Twin = R9bPartner(TEXT("twin"), TEXT("offset"), FVector(100, 0, 0));
    Twin.Animation = R9bIdle;
    Targets.Partners = { Twin };
    Targets.DistanceRules = { R9bRule(TEXT("twin"), 100.5, -1, -1, TEXT("hand_r"), TEXT("hand_r")) };
    Run(Targets);
    TestEqual(TEXT("100 cm apart is inside 100.5"), Status(TEXT("partner_distance")), FString(TEXT("passed")));
    TestTrue(TEXT("A copy is kept without any box"), IFileManager::Get().FileExists(*(Take / TEXT("targets.json"))));
    Targets.DistanceRules[0].MaxCm = 99.5;
    TestEqual(TEXT("99.5 fails the review"), Run(Targets), 1);
    const FJJReviewFinding* Finding = Bundle.Findings.FindByPredicate([](const FJJReviewFinding& Item)
    {
        return Item.Check == TEXT("partner_distance");
    });
    TestTrue(TEXT("Measured 100, not compared with the source"), Finding && FMath::IsNearlyEqual(Finding->Measured, 100.0, 0.05) && !Finding->bInSource && Finding->SourceMeasured < 0);

    // Me on the twin's hand.
    Targets.Partners[0].Align = TEXT("attach_me");
    Targets.Partners[0].Socket = TEXT("hand_r");
    Run(Targets);
    TestEqual(TEXT("Attached: feet are skipped"), Status(TEXT("foot_sliding")), FString(TEXT("skipped")));
    TestEqual(TEXT("Attached: floor is skipped"), Status(TEXT("penetration")), FString(TEXT("skipped")));
    const FString Markdown = Text(Take / TEXT("review.md"));
    TestTrue(TEXT("The summary says why"), Markdown.Contains(TEXT("자동: twin에 붙어 발밑에 바닥이 없음")));
    TestTrue(TEXT("The summary names the partner"), Markdown.Contains(TEXT("대상: twin(Tutorial_Idle, 나를 hand_r에 붙임)")));
    TestFalse(TEXT("clip.json does not keep the automatic skip"), Text(Directory / TEXT("clip.json")).Contains(TEXT("자동:")));

    Targets.Partners[0].Mesh = R9bCube;
    Targets.DistanceRules[0].MaxCm = 1000;
    TestEqual(TEXT("A mesh that does not fit fails the review"), Run(Targets), 1);
    TestTrue(TEXT("The failure names the mismatch"), Bundle.Checks.ContainsByPredicate([](const FJJReviewCheckResult& Row)
    {
        return Row.Check == TEXT("partner_distance") && Row.Status == TEXT("failed") && Row.Message.Contains(TEXT("맞지 않음"));
    }));

    // A mesh without an animation stands in its reference pose.
    Targets.Partners[0].Animation.Reset();
    Targets.Partners[0].Align = TEXT("offset");
    Targets.DistanceRules.Reset();
    Run(Targets);
    TestTrue(TEXT("Mesh only resolves"), !Bundle.Warnings.ContainsByPredicate([](const FString& Warning)
    {
        return Warning.StartsWith(TEXT("twin"));
    }));

    Targets.Partners.Reset();
    Run(Targets);
    TestFalse(TEXT("Partner removed: feet are checked again"), Status(TEXT("foot_sliding")).Contains(TEXT("skipped")));
    TestFalse(TEXT("Partner removed: the copy is gone"), IFileManager::Get().FileExists(*(Take / TEXT("targets.json"))));
    IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Directory), false, true);
    return true;
}

// Real panel in a real animation editor. Uses the default output folder, in a folder this test creates and removes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR9bPanelTest, "JJAnimReviewKit.R9b.PanelPartner", R9bTestFlags)

bool FJJAnimReviewR9bPanelTest::RunTest(const FString& Parameters)
{
    const FString Directory = R9bDirectory(FString(), R9bIdle);
    if (IFileManager::Get().DirectoryExists(*Directory))
    {
        AddError(TEXT("A real review folder exists for the engine test clip; refusing to touch it."));
        return false;
    }
    FString Error;
    const TStrongObjectPtr<UAnimSequence> Idle(JJAnimReviewEngineCompat::LoadAnimation(R9bIdle, Error));
    auto* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
    if (!TestTrue(TEXT("Clip and editor are available"), Idle.IsValid() && Subsystem))
    {
        return false;
    }
    FJJReviewTargets Empty;
    Empty.Asset = R9bIdle;
    FJJReviewTargets Start = Empty;
    Start.Boxes = { R9bBox(TEXT("partner"), FVector(10, 0, 50)) };
    JJAnimReviewService::SaveTargets(R9bIdle, Empty, Start, Error);
    Subsystem->OpenEditorForAsset(Idle.Get());
    if (IAssetEditorInstance* Instance = Subsystem->FindEditorForAsset(Idle.Get(), false))
    {
        const TSharedRef<IAnimationEditor> Editor = StaticCastSharedRef<IAnimationEditor>(static_cast<IAnimationEditor*>(Instance)->AsShared());
        FString Status;
        auto Open = [&]()
        {
            TSharedRef<SJJAnimReviewTargetPanel> Panel = SNew(SJJAnimReviewTargetPanel).Editor(TWeakPtr<IAnimationEditor>(Editor))
                .SelectedBones([]()
                {
                    return TArray<FName>{ FName(TEXT("hand_r")) };
                })
                .SelectedRange([]()
                {
                    return FIntPoint(2, 6);
                })
                .Status([&Status](const FString& Message)
                {
                    Status = Message;
                });
            Panel->Reload(false);
            return Panel;
        };
        auto Disk = [&]()
        {
            FJJReviewTargets Value;
            JJAnimReviewService::ReadTargets(R9bIdle, Value, Error);
            return Value;
        };
        TSharedRef<SJJAnimReviewTargetPanel> Panel = Open();
        FTransform Before;
        FTransform After;
        FTransform BoxBefore;
        FTransform BoxAfter;
        FVector Size;
        Panel->GetWorldBox(0, BoxBefore, Size);
        auto Stays = [&](const TCHAR* Label)
        {
            const bool bPartner = Panel->GetWorldPartner(0, After);
            const bool bBox = Panel->GetWorldBox(0, BoxAfter, Size);
            TestTrue(FString::Printf(TEXT("%s: partner stays (%s -> %s) %s"), Label, *Before.ToHumanReadableString(), *After.ToHumanReadableString(), *Status),
                bPartner && After.Equals(Before, 0.05));
            TestTrue(FString::Printf(TEXT("%s: floor box stays (%s -> %s)"), Label, *BoxBefore.GetLocation().ToString(), *BoxAfter.GetLocation().ToString()),
                bBox && BoxAfter.Equals(BoxBefore, 0.05));
        };

        TestTrue(TEXT("Add button"), R9bClickIn(Panel, TEXT("상대 추가")));
        TestTrue(TEXT("The new partner is selected and shown: ") + Status, Panel->PartnerCount() == 1 && Panel->HasPartnerSelection() && Panel->GetWorldPartner(0, Before));
        TestTrue(TEXT("Dragging starts"), Panel->StartDrag(true));
        Panel->Drag(FVector(5, 7, 30), FRotator(10, 20, 0), FVector::ZeroVector);
        Panel->EndDrag();
        Panel->GetWorldPartner(0, After);
        TestTrue(TEXT("The partner moves by the drag"), (After.GetLocation() - Before.GetLocation()).Equals(FVector(5, 7, 30), 0.05));
        Before = After;

        const TArray<FString> Order = { TEXT("상대를 내 소켓에"), TEXT("나를 상대 소켓에"), TEXT("시작 위치 차이"), TEXT("나를 상대 소켓에") };
        for (const FString& Option : Order)
        {
            TestTrue(TEXT("Can pick ") + Option, R9bPick(Panel, Option));
            Stays(*Option);
        }
        TArray<TSharedRef<SWidget>> Boxes;
        R9bCollect(Panel, TEXT("SCheckBox"), Boxes);
        if (TestFalse(TEXT("Position only check box"), Boxes.IsEmpty()))
        {
            static_cast<SCheckBox&>(Boxes.Last().Get()).ToggleCheckedState();
            Stays(TEXT("Position only"));
        }

        // The screen and the review must place us the same way.
        auto* Preview = Editor->GetPersonaToolkit()->GetPreviewMeshComponent();
        Panel->Close();
        const FJJReviewTargets Saved = Disk();
        if (TestTrue(TEXT("Saved as attach_me, position only: ") + Status, Saved.Partners.Num() == 1 && Saved.Partners[0].Align == TEXT("attach_me") && Saved.Partners[0].bPositionOnly))
        {
            TestFalse(TEXT("Box and partner names differ"), Saved.Partners[0].Name.Equals(TEXT("partner"), ESearchCase::IgnoreCase));
            TArray<double> Times;
            FJJReviewPoseData Pose;
            JJAnimReviewEngineCompat::GetSourceTimes(Idle.Get(), Times, Error);
            JJAnimReviewEngineCompat::Sample(Idle.Get(), Times, Pose, Error);
            const auto Frame = JJAnimReviewTargets::SceneFrame(JJAnimReviewEngineCompat::ResolveTargets(Idle.Get(), Saved), Pose, Pose.Samples[0]);
            const FTransform Expected = Frame.Partners[0].Component.GetRelativeTransform(Frame.MyComponent);
            const FTransform Shown = Before.GetRelativeTransform(Preview->GetComponentTransform());
            TestTrue(FString::Printf(TEXT("Screen %s, review %s"), *Shown.ToHumanReadableString(), *Expected.ToHumanReadableString()), Shown.Equals(Expected, 0.05));
        }

        Panel = Open();
        TestTrue(TEXT("Reload keeps the place"), Panel->GetWorldPartner(0, After) && After.Equals(Before, 0.05));
        Panel->Select(0);
        TestFalse(TEXT("Selecting a box clears the partner selection"), Panel->HasPartnerSelection());
        TestTrue(TEXT("Box can hang on the partner"), R9bPick(Panel, TEXT("상대 본/소켓")));
        Stays(TEXT("Box on partner"));
        Panel->SelectPartner(0);
        TestTrue(TEXT("Distance rule button"), R9bClickIn(Panel, TEXT("거리 조건 추가")));
        Panel->Close();
        const FJJReviewTargets Ruled = Disk();
        TestTrue(TEXT("Box anchor saved: ") + Status, Ruled.Boxes.Num() == 1 && Ruled.Boxes[0].Anchor.Kind == TEXT("partner"));
        TestTrue(TEXT("Rule uses the selected bone and range"), Ruled.DistanceRules.Num() == 1 && Ruled.DistanceRules[0].MyBone == TEXT("hand_r")
            && Ruled.DistanceRules[0].PartnerBone == TEXT("hand_r") && Ruled.DistanceRules[0].StartFrame == 2 && Ruled.DistanceRules[0].EndFrame == 6);

        Panel = Open();
        Panel->SelectPartner(0);
        TestTrue(TEXT("Delete button"), R9bClickIn(Panel, TEXT("상대 삭제")));
        TestTrue(TEXT("Deleting the host leaves the box in place"), Panel->PartnerCount() == 0 && Panel->GetWorldBox(0, BoxAfter, Size) && BoxAfter.Equals(BoxBefore, 0.05));
        GEditor->UndoTransaction();
        TestTrue(TEXT("One undo brings the partner back"), Panel->PartnerCount() == 1 && Panel->GetWorldPartner(0, After) && After.Equals(Before, 0.05));
        GEditor->RedoTransaction();
        Panel->Close();
        const FJJReviewTargets Removed = Disk();
        TestTrue(TEXT("Partner and its rule are gone, the box is on the floor: ") + Status, Removed.Partners.IsEmpty() && Removed.DistanceRules.IsEmpty()
            && Removed.Boxes.Num() == 1 && Removed.Boxes[0].Anchor.Kind == TEXT("floor"));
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
