#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "JJAnimReviewChecks.h"
#include "JJAnimReviewFindings.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewStore.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace JJAnimReviewKitR8TestsPrivate
{
    constexpr EAutomationTestFlags R8TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

    const FString R8Content = TEXT("pose_md5_v2:00000000000000000000000000000008");
    const FString R8Asset = TEXT("/Game/ClaudeTest/Fake.Fake");

    FJJReviewBundle R8Bundle(int32 TakeNumber)
    {
        FJJReviewBundle Bundle;
        Bundle.Asset = R8Asset;
        Bundle.Clip.Asset = R8Asset;
        Bundle.TakeNumber = TakeNumber;
        Bundle.Take = FString::Printf(TEXT("take_%d"), TakeNumber);
        Bundle.ContentId = R8Content;
        Bundle.CreatedUtc = TEXT("2026-12-22T00:00:00Z");
        Bundle.UpdatedUtc = Bundle.CreatedUtc;
        return Bundle;
    }

    FJJReviewCheckResult R8Check(const TCHAR* Check, const TCHAR* Bone, double Measured, int32 Frame = 0,
        const TCHAR* Status = TEXT("failed"), const TCHAR* Unit = TEXT("cm"), const TCHAR* Message = TEXT(""))
    {
        FJJReviewCheckResult Result;
        Result.Check = Check;
        Result.Status = Status;
        Result.Bone = Bone ? FName(Bone) : NAME_None;
        Result.StartFrame = Frame;
        Result.EndFrame = Frame + 1;
        Result.Measured = Measured;
        Result.Threshold = 2.0;
        Result.Unit = Unit;
        Result.Message = Message;
        return Result;
    }

    const FJJReviewFinding* R8Find(const TArray<FJJReviewFinding>& Findings, const TCHAR* Check, const TCHAR* Bone)
    {
        return Findings.FindByPredicate([&](const FJJReviewFinding& Item)
        {
            return Item.Check == Check && Item.Bone == FName(Bone);
        });
    }

    FString R8Write(const TSharedPtr<FJsonObject>& Object)
    {
        FString Out;
        FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Out));
        return Out;
    }

    TSharedPtr<FJsonObject> R8Parse(const FString& Json)
    {
        TSharedPtr<FJsonObject> Object;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        return Object;
    }

    // Turns a current record into the shape the v2 writer produced.
    TSharedPtr<FJsonObject> R8AsV2(const FJJReviewBundle& Bundle)
    {
        FString Json;
        JJAnimReviewModel::ToJson(Bundle, Json);
        const TSharedPtr<FJsonObject> Object = R8Parse(Json);
        Object->SetNumberField(TEXT("schemaVersion"), 2);
        Object->SetArrayField(TEXT("poseDifferences"), {});
        for (const auto& Value : Object->GetArrayField(TEXT("annotations")))
        {
            const TSharedPtr<FJsonObject> Note = Value->AsObject();
            Note->RemoveField(TEXT("replies"));
            Note->RemoveField(TEXT("poseResults"));
            Note->SetStringField(TEXT("reply"), TEXT(""));
            Note->SetStringField(TEXT("direction"), TEXT(""));
            Note->SetStringField(TEXT("amount"), TEXT(""));
            Note->SetBoolField(TEXT("bFromPreviousVersion"), false);
        }
        for (const auto& Value : Object->GetArrayField(TEXT("annotations")))
        {
            Value->AsObject()->RemoveField(TEXT("author"));
            Value->AsObject()->RemoveField(TEXT("reply"));
        }
        Object->RemoveField(TEXT("clip"));
        Object->RemoveField(TEXT("findings"));
        Object->RemoveField(TEXT("takeDifferences"));
        const TSharedPtr<FJsonObject> Profile = Object->GetObjectField(TEXT("profileSettings"));
        Profile->RemoveField(TEXT("ignoredBones"));
        Profile->RemoveField(TEXT("bGroundFromClip"));
        Profile->RemoveField(TEXT("jointStandard"));
        for (const auto& Entry : Profile->GetObjectField(TEXT("checks"))->Values)
        {
            Entry.Value->AsObject()->RemoveField(TEXT("severity"));
        }
        return Object;
    }
}

using namespace JJAnimReviewKitR8TestsPrivate;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR8V2Test, "JJAnimReviewKit.R8.ReadsV2Records", R8TestFlags)

bool FJJAnimReviewR8V2Test::RunTest(const FString& Parameters)
{
    FJJReviewBundle Bundle = R8Bundle(2);
    Bundle.bEstimatedProfile = true;
    Bundle.CheckStatus = TEXT("failed");
    Bundle.Checks = { R8Check(TEXT("pop"), TEXT("hand_r"), 60, 3, TEXT("failed"), TEXT("deg")),
        R8Check(TEXT("take_difference"), TEXT("hand_l"), 9) };

    FJJReviewBundle Loaded;
    FString Error;
    const bool bRead = JJAnimReviewModel::FromJson(R8Write(R8AsV2(Bundle)), Loaded, Error);
    if (!TestTrue(FString::Printf(TEXT("v2 record reads (%s)"), *Error), bRead))
    {
        return false;
    }
    TestTrue(FString::Printf(TEXT("Migrated record validates (%s)"), *Error), JJAnimReviewModel::ValidateBundle(Loaded, Error));
    TestEqual(TEXT("Migrated to v6 in memory"), Loaded.SchemaVersion, 6);
    TestEqual(TEXT("Raw check kept"), Loaded.Checks.Num(), 1);
    TestEqual(TEXT("Old take differences are not carried into v6"), Loaded.TakeDifferences.Num(), 0);
    TestEqual(TEXT("No invented findings"), Loaded.Findings.Num(), 0);
    TestEqual(TEXT("Clip asset filled"), Loaded.Clip.Asset, R8Asset);
    TestTrue(TEXT("Recorded failure is still shown"), JJAnimReviewModel::MakeMarkdown(Loaded).Contains(TEXT("failed pop hand_r")));

    const TSharedPtr<FJsonObject> Unknown = R8AsV2(Bundle);
    Unknown->SetStringField(TEXT("future"), TEXT("x"));
    TestFalse(TEXT("v2 with an unknown field is rejected"), JJAnimReviewModel::FromJson(R8Write(Unknown), Loaded, Error));
    const TSharedPtr<FJsonObject> Missing = R8AsV2(Bundle);
    Missing->RemoveField(TEXT("take"));
    TestFalse(TEXT("v2 with a missing field is rejected"), JJAnimReviewModel::FromJson(R8Write(Missing), Loaded, Error));
    const TSharedPtr<FJsonObject> Mixed = R8AsV2(Bundle);
    Mixed->SetArrayField(TEXT("findings"), {});
    TestFalse(TEXT("v2 carrying v3 fields is rejected"), JJAnimReviewModel::FromJson(R8Write(Mixed), Loaded, Error));
    return true;
}

// Optional: -JJReviewRecords=<folder holding COPIES of saved asset folders>. Never point it at the live folder.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR8RecordsTest, "JJAnimReviewKit.R8.SavedRecordCopies", R8TestFlags)

bool FJJAnimReviewR8RecordsTest::RunTest(const FString& Parameters)
{
    FString Root;
    if (!FParse::Value(FCommandLine::Get(), TEXT("JJReviewRecords="), Root))
    {
        AddInfo(TEXT("No -JJReviewRecords= folder given; nothing checked."));
        return true;
    }
    TArray<FString> Files;
    IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("review.json"), true, false);
    int32 Read = 0;
    int32 Version2 = 0;
    int32 Version1 = 0;
    for (const FString& File : Files)
    {
        FString Json;
        FString Error;
        FJJReviewBundle Bundle;
        FFileHelper::LoadFileToString(Json, *File);
        const TSharedPtr<FJsonObject> Object = R8Parse(Json);
        const int32 Version = Object ? static_cast<int32>(Object->GetNumberField(TEXT("schemaVersion"))) : 0;
        if (Version == 1)
        {
            // v1 was already rejected before R8.
            ++Version1;
            TestFalse(TEXT("v1 stays rejected"), JJAnimReviewModel::FromJson(Json, Bundle, Error));
            continue;
        }
        const bool bValid = JJAnimReviewModel::FromJson(Json, Bundle, Error) && JJAnimReviewModel::ValidateBundle(Bundle, Error);
        if (!bValid)
        {
            AddError(FString::Printf(TEXT("Unreadable record %s: %s"), *File, *Error));
            continue;
        }
        ++Read;
        Version2 += Version == 2 ? 1 : 0;
        const FString Markdown = JJAnimReviewModel::MakeMarkdown(Bundle);
        TestTrue(FString::Printf(TEXT("Summary fits 6000 bytes: %s"), *File), FTCHARToUTF8(*Markdown).Length() <= 6000);
        const bool bHasFailure = Bundle.Checks.ContainsByPredicate([](const FJJReviewCheckResult& Check)
        {
            return Check.Status == TEXT("failed");
        });
        if (Bundle.Findings.IsEmpty() && bHasFailure)
        {
            TestTrue(FString::Printf(TEXT("Failures stay visible: %s"), *File), Markdown.Contains(TEXT("- failed ")));
        }
    }
    AddInfo(FString::Printf(TEXT("Records %d, read %d, v2 %d, v1 rejected %d"), Files.Num(), Read, Version2, Version1));
    TestTrue(TEXT("Some records were found"), Files.Num() > 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR8ProfileTest, "JJAnimReviewKit.R8.ProfileFile", R8TestFlags)

bool FJJAnimReviewR8ProfileTest::RunTest(const FString& Parameters)
{
    const FString Skeleton = TEXT("/Game/Fake/SK.SK");
    auto Make = [&](const FString& Settings)
    {
        return FString::Printf(TEXT("{\"schemaVersion\":1,\"skeleton\":\"%s\",\"settings\":%s}"), *Skeleton, *Settings);
    };
    const FJJReviewProfileSettings Defaults;
    FJJReviewProfileSettings Settings;
    FString Error;
    TestTrue(FString::Printf(TEXT("Severity-only override (%s)"), *Error), JJAnimReviewModel::ProfileFromJson(
        Make(TEXT("{\"ignoredBones\":[\"ik_*\"],\"checks\":{\"pop\":{\"severity\":\"warning\"}}}")), Skeleton, Settings, Error));
    TestEqual(TEXT("Severity changed"), Settings.Checks[TEXT("pop")].Severity, FString(TEXT("warning")));
    TestEqual(TEXT("Threshold kept from defaults"), Settings.Checks[TEXT("pop")].Threshold, Defaults.Checks[TEXT("pop")].Threshold);
    TestEqual(TEXT("Other checks kept"), Settings.Checks.Num(), Defaults.Checks.Num());
    TestTrue(TEXT("Wildcard ignores"), JJAnimReviewFindings::IsIgnoredBone(TEXT("IK_hand_l"), Settings.IgnoredBones));
    TestFalse(TEXT("Other bones stay"), JJAnimReviewFindings::IsIgnoredBone(TEXT("hand_l"), Settings.IgnoredBones));

    const FString Bad[] =
    {
        Make(TEXT("{\"unknown\":1}")), Make(TEXT("{\"checks\":{\"nope\":{\"threshold\":1}}}")),
        Make(TEXT("{\"checks\":{\"pop\":{\"severity\":\"loud\"}}}")), Make(TEXT("{\"checks\":{\"pop\":{\"extra\":1}}}")), TEXT("{broken")
    };
    for (const FString& Json : Bad)
    {
        TestFalse(TEXT("Rejected: ") + Json, JJAnimReviewModel::ProfileFromJson(Json, Skeleton, Settings, Error));
    }
    TestFalse(TEXT("Another skeleton is rejected"),
        JJAnimReviewModel::ProfileFromJson(Make(TEXT("{}")), TEXT("/Game/Other.Other"), Settings, Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR8ClipTest, "JJAnimReviewKit.R8.ClipInfo", R8TestFlags)

bool FJJAnimReviewR8ClipTest::RunTest(const FString& Parameters)
{
    FString Error;
    FJJReviewClipInfo Clip;
    Clip.Asset = R8Asset;
    TestTrue(TEXT("Defaults are valid"), JJAnimReviewModel::ValidateClip(Clip, R8Asset, Error));
    TestFalse(TEXT("Another asset is rejected"), JJAnimReviewModel::ValidateClip(Clip, TEXT("/Game/Other.Other"), Error));
    Clip.Loop = TEXT("Loop");
    TestFalse(TEXT("Loop mode is exact"), JJAnimReviewModel::ValidateClip(Clip, R8Asset, Error));
    Clip.Loop = TEXT("oneshot");
    FJJReviewSkippedCheck Skip;
    Skip.Check = TEXT("foot_sliding");
    Clip.SkipChecks = { Skip };
    TestFalse(TEXT("A skip needs a reason"), JJAnimReviewModel::ValidateClip(Clip, R8Asset, Error));
    Clip.SkipChecks[0].Reason = TEXT("hanging");
    TestTrue(TEXT("A skip with a reason is valid"), JJAnimReviewModel::ValidateClip(Clip, R8Asset, Error));
    Clip.SkipChecks[0].Check = TEXT("nope");
    TestFalse(TEXT("An unknown check is rejected"), JJAnimReviewModel::ValidateClip(Clip, R8Asset, Error));

    const FString Output = TEXT("ClaudeTests_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FString Root;
    FJJAnimReviewStore::ResolveOutputRoot(Output, Root, Error);
    Clip.SkipChecks[0].Check = TEXT("foot_sliding");
    {
        FJJAnimReviewStore Store;
        TestTrue(TEXT("Store opens"), Store.Open(Output, R8Asset, Error));
        TestTrue(FString::Printf(TEXT("Clip saves (%s)"), *Error), Store.SaveClip(Clip, Error));
        FJJReviewClipInfo Read;
        TestTrue(TEXT("Clip reads"), Store.ReadClip(Read, Error));
        TestEqual(TEXT("Loop survives"), Read.Loop, Clip.Loop);
        TestTrue(TEXT("Skip survives"), Read.SkipChecks.Num() == 1 && Read.SkipChecks[0].Reason == TEXT("hanging"));
        const FString Path = Root / JJAnimReviewModel::AssetDirectoryKey(R8Asset) / TEXT("clip.json");
        FFileHelper::SaveStringToFile(TEXT("{broken"), *Path);
        TestFalse(TEXT("A broken clip.json is reported"), Store.ReadClip(Read, Error));
        TestFalse(TEXT("A broken clip.json is not overwritten"), Store.SaveClip(Clip, Error));
        FString Kept;
        FFileHelper::LoadFileToString(Kept, *Path);
        TestEqual(TEXT("Broken content preserved"), Kept, FString(TEXT("{broken")));
    }
    TestFalse(TEXT("Lock file removed after release"),
        IFileManager::Get().FileExists(*(Root / JJAnimReviewModel::AssetDirectoryKey(R8Asset) / TEXT(".writer.lock"))));
    IFileManager::Get().DeleteDirectory(*Root, false, true);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR8CompareTest, "JJAnimReviewKit.R8.CompareWithSourceAndPrevious", R8TestFlags)

bool FJJAnimReviewR8CompareTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewFindings;
    TArray<FJJReviewFinding> Current = Group({ R8Check(TEXT("foot_sliding"), TEXT("foot_l"), 5, 1),
        R8Check(TEXT("foot_sliding"), TEXT("foot_l"), 8, 9), R8Check(TEXT("foot_sliding"), TEXT("foot_r"), 5),
        R8Check(TEXT("foot_sliding"), TEXT("ball_l"), 5), R8Check(TEXT("foot_sliding"), TEXT("ball_r"), 5),
        R8Check(TEXT("foot_sliding"), TEXT("hand_l"), 5) });
    if (const FJJReviewFinding* Foot = R8Find(Current, TEXT("foot_sliding"), TEXT("foot_l")))
    {
        TestEqual(TEXT("Ranges are merged"), Foot->RangeCount, 2);
        TestEqual(TEXT("Peak value"), Foot->Measured, 8.0);
        TestEqual(TEXT("Peak frame"), Foot->PeakStartFrame, 9);
    }
    // Two sources: the larger baseline counts.
    TArray<FJJReviewFinding> Sources = Group({ R8Check(TEXT("foot_sliding"), TEXT("ball_l"), 3) });
    Sources.Append(Group({ R8Check(TEXT("foot_sliding"), TEXT("ball_l"), 5.2) }));
    const TArray<FJJReviewFinding> Previous = Group({ R8Check(TEXT("foot_sliding"), TEXT("foot_l"), 4),
        R8Check(TEXT("foot_sliding"), TEXT("foot_r"), 5.1), R8Check(TEXT("foot_sliding"), TEXT("ball_r"), 9),
        R8Check(TEXT("foot_sliding"), TEXT("pelvis"), 9) });
    FJJReviewBundle PreviousBundle = R8Bundle(4);
    PreviousBundle.Findings = Previous;
    for (FJJReviewFinding& Finding : PreviousBundle.Findings)
    {
        Finding.FirstSeenTake = TEXT("take_2");
    }
    Compare(Current, Sources, &Previous, &PreviousBundle, TEXT("take_5"));
    auto State = [&](const TCHAR* Bone)
    {
        const FJJReviewFinding* Item = R8Find(Current, TEXT("foot_sliding"), Bone);
        return Item ? Item->State : FString(TEXT("absent"));
    };
    TestEqual(TEXT("worse"), State(TEXT("foot_l")), FString(TEXT("worse")));
    TestEqual(TEXT("same"), State(TEXT("foot_r")), FString(TEXT("same")));
    TestEqual(TEXT("better"), State(TEXT("ball_r")), FString(TEXT("better")));
    TestEqual(TEXT("new"), State(TEXT("hand_l")), FString(TEXT("new")));
    TestEqual(TEXT("gone"), State(TEXT("pelvis")), FString(TEXT("gone")));
    TestEqual(TEXT("First seen is carried"), R8Find(Current, TEXT("foot_sliding"), TEXT("foot_r"))->FirstSeenTake, FString(TEXT("take_2")));
    TestEqual(TEXT("New finding starts here"), R8Find(Current, TEXT("foot_sliding"), TEXT("hand_l"))->FirstSeenTake, FString(TEXT("take_5")));
    TestTrue(TEXT("Not worse than the source is folded"), R8Find(Current, TEXT("foot_sliding"), TEXT("ball_l"))->bInSource);
    TestFalse(TEXT("Without a source value nothing is folded"), R8Find(Current, TEXT("foot_sliding"), TEXT("foot_r"))->bInSource);
    // The same failure over several takes is still a failure.
    TestEqual(TEXT("Status fails on unchanged failures"), CheckStatus(Current, {}), FString(TEXT("failed")));

    TArray<FJJReviewFinding> Folded = Group({ R8Check(TEXT("pop"), TEXT("hand_r"), 5) });
    Compare(Folded, Group({ R8Check(TEXT("pop"), TEXT("hand_r"), 5) }), nullptr, nullptr, TEXT("take_1"));
    TestEqual(TEXT("Only source problems pass"), CheckStatus(Folded, {}), FString(TEXT("passed")));
    TestEqual(TEXT("A failure without a bone still fails"),
        CheckStatus(Folded, { R8Check(TEXT("pop"), nullptr, 0) }), FString(TEXT("failed")));
    TestEqual(TEXT("Warnings stay warnings"),
        CheckStatus(Group({ R8Check(TEXT("pop"), TEXT("hand_r"), 5, 0, TEXT("warning")) }), {}), FString(TEXT("warning")));

    const TArray<FJJReviewFinding> Axes = Group({
        R8Check(TEXT("joint_limits"), TEXT("calf_l"), 5, 0, TEXT("warning"), TEXT("deg"), TEXT("axis=twist limit")),
        R8Check(TEXT("joint_limits"), TEXT("calf_l"), 6, 0, TEXT("warning"), TEXT("deg"), TEXT("axis=swing1 limit")) });
    TestEqual(TEXT("Joint axes stay separate"), Axes.Num(), 2);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR8MarkdownTest, "JJAnimReviewKit.R8.Markdown", R8TestFlags)

bool FJJAnimReviewR8MarkdownTest::RunTest(const FString& Parameters)
{
    FJJReviewBundle Bundle = R8Bundle(3);
    Bundle.CheckStatus = TEXT("failed");
    Bundle.Clip.Sources = { TEXT("/Game/Src.Src") };
    for (int32 Index = 0; Index < 30; ++Index)
    {
        Bundle.Checks.Add(R8Check(TEXT("pop"), *FString::Printf(TEXT("bone_%02d"), Index), 3 + Index, Index));
    }
    Bundle.Checks.Add(R8Check(TEXT("foot_sliding"), TEXT("foot_l"), 5));
    Bundle.Findings = JJAnimReviewFindings::Group(Bundle.Checks);
    JJAnimReviewFindings::Compare(Bundle.Findings, JJAnimReviewFindings::Group({ R8Check(TEXT("foot_sliding"), TEXT("foot_l"), 5) }),
        nullptr, nullptr, Bundle.Take);
    FJJReviewAnnotation Note;
    Note.AnnotationId = TEXT("n");
    Note.AuthoredTake = Bundle.Take;
    Note.AuthoredContentId = Bundle.ContentId;
    Note.Text = FString::ChrN(900, TEXT('w')) + TEXT("END");
    Bundle.Annotations.Add(Note);
    const FString Markdown = JJAnimReviewModel::MakeMarkdown(Bundle);
    TArray<FString> Lines;
    Markdown.ParseIntoArrayLines(Lines);
    const int32 Shown = Lines.FilterByPredicate([](const FString& Line)
    {
        return Line.StartsWith(TEXT("- failed "));
    }).Num();
    TestEqual(TEXT("At most 20 problems are listed"), Shown, 20);
    TestTrue(TEXT("The largest comes first"), Markdown.Find(TEXT("bone_29")) < Markdown.Find(TEXT("bone_28")));
    TestTrue(TEXT("The rest is counted"), Markdown.Contains(TEXT("남은 지적: pop 10")));
    TestTrue(TEXT("Source problems are folded"), Markdown.Contains(TEXT("원본에도 있음: 1 (foot_sliding 1)"))
        && !Markdown.Contains(TEXT("- failed foot_sliding")));
    TestTrue(TEXT("Long notes are not cut"), Markdown.Contains(TEXT("wEND")));
    TestTrue(TEXT("Source is named"), Markdown.Contains(TEXT("/Game/Src.Src")));
    TestTrue(TEXT("Budget kept"), FTCHARToUTF8(*Markdown).Length() <= 6000);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR8SkipTest, "JJAnimReviewKit.R8.SkippedChecks", R8TestFlags)

bool FJJAnimReviewR8SkipTest::RunTest(const FString& Parameters)
{
    FJJReviewPoseData Pose;
    Pose.BoneNames = { TEXT("root") };
    Pose.ParentIndices = { -1 };
    for (int32 Frame = 0; Frame < 4; ++Frame)
    {
        FJJReviewPoseSample& Sample = Pose.Samples.AddDefaulted_GetRef();
        Sample.SourceFrame = Frame;
        Sample.TimeSeconds = Frame / 30.0;
        Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(FTransform::Identity));
        Sample.RootMotion = Sample.ComponentTransforms[0];
    }
    FJJReviewCheckContext Context;
    FJJReviewSkippedCheck Skip;
    Skip.Check = TEXT("pop");
    Skip.Reason = TEXT("intended snap");
    Context.SkipChecks = { Skip };
    const TArray<FJJReviewCheckResult> Results = JJAnimReviewChecks::Evaluate(Pose, FJJReviewProfileSettings(), Context);
    auto Count = [&](const TCHAR* Check)
    {
        return Results.FilterByPredicate([&](const FJJReviewCheckResult& Item)
        {
            return Item.Check == Check && Item.Status == TEXT("skipped");
        }).Num();
    };
    TestEqual(TEXT("Skipped once with its reason"), Count(TEXT("pop")), 1);
    TestEqual(TEXT("Loop check is off for one-shots"), Count(TEXT("loop_mismatch")), 1);
    TestEqual(TEXT("The removed socket check reports nothing"), Count(TEXT("socket_drift")), 0);
    return true;
}

#endif
