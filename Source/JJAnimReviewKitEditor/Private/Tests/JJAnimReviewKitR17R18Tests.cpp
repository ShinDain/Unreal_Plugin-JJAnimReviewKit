#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimSequence.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "JJAnimReviewChecks.h"
#include "JJAnimReviewEngineCompat.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewService.h"
#include "JJAnimReviewStore.h"
#include "JJAnimReviewWeapons.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/StrongObjectPtr.h"

namespace JJAnimReviewKitR17R18TestsPrivate
{
    constexpr EAutomationTestFlags R17R18TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

    FString R17Asset(const TCHAR* Name)
    {
        return FString::Printf(TEXT("/Game/ClaudeTest/%s.%s"), Name, Name);
    }

    FJJReviewAnnotation R17Note(const TCHAR* Id, int32 Frame, const TCHAR* Author = TEXT("ai"))
    {
        FJJReviewAnnotation Note;
        Note.AnnotationId = Id;
        Note.Author = Author;
        Note.Text = Id;
        Note.Frame = Frame;
        Note.EndFrame = Frame;
        Note.Bones = { TEXT("hand_l") };
        Note.Bone = TEXT("hand_l");
        Note.AuthoredTake = TEXT("take_1");
        Note.AuthoredContentId = TEXT("pose_md5_v2:00000000000000000000000000000017");
        return Note;
    }

    void R17Write(const FString& Root, const FString& Folder, const FString& Asset, int32 Take,
        const TArray<FJJReviewAnnotation>& Notes)
    {
        FJJReviewBundle Bundle;
        Bundle.Asset = Asset;
        Bundle.Clip.Asset = Asset;
        Bundle.TakeNumber = Take;
        Bundle.Take = FString::Printf(TEXT("take_%d"), Take);
        Bundle.ContentId = TEXT("pose_md5_v2:00000000000000000000000000000017");
        Bundle.CreatedUtc = TEXT("2026-12-24T00:00:00Z");
        Bundle.UpdatedUtc = Bundle.CreatedUtc;
        Bundle.Annotations = Notes;
        FString Json;
        JJAnimReviewModel::ToJson(Bundle, Json);
        FFileHelper::SaveStringToFile(Json, *(Root / Folder / Bundle.Take / TEXT("review.json")),
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }

    FString R17Ids(const TArray<FJJReviewQuestion>& Questions)
    {
        TArray<FString> Ids;
        for (const FJJReviewQuestion& Question : Questions)
        {
            Ids.Add(Question.Annotation.AnnotationId);
        }
        return FString::Join(Ids, TEXT(","));
    }

    FJJReviewVector R18Vector(double X, double Y, double Z)
    {
        FJJReviewVector Result;
        Result.X = X;
        Result.Y = Y;
        Result.Z = Z;
        return Result;
    }

    // root, weapon_r, hand_l, spine_05. Only the named positions move.
    struct FR18Frame
    {
        double WeaponZ = 100.0;
        double HandDistance = 0.0;
        double BodyDistance = 100.0;
    };

    FJJReviewPoseData R18Pose(const TArray<FR18Frame>& Frames, int32 Rate)
    {
        FJJReviewPoseData Pose;
        Pose.RateNumerator = Rate;
        Pose.RateDenominator = 1;
        Pose.BoneNames = { TEXT("root"), TEXT("weapon_r"), TEXT("hand_l"), TEXT("spine_05") };
        Pose.ParentIndices = { INDEX_NONE, 0, 0, 0 };
        for (int32 Index = 0; Index < Frames.Num(); ++Index)
        {
            const FR18Frame& Frame = Frames[Index];
            FJJReviewPoseSample Sample;
            Sample.SourceFrame = Index;
            Sample.TimeSeconds = static_cast<double>(Index) / Rate;
            for (const FVector& Position : { FVector::ZeroVector, FVector(0, 0, Frame.WeaponZ),
                    FVector(5, Frame.HandDistance, Frame.WeaponZ), FVector(5, Frame.BodyDistance, Frame.WeaponZ) })
            {
                Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(FTransform(Position)));
            }
            Sample.RootMotion = FJJReviewTransform::FromTransform(FTransform::Identity);
            Pose.Samples.Add(Sample);
        }
        Pose.DurationSeconds = Pose.Samples.Last().TimeSeconds;
        return Pose;
    }

    FJJReviewWeapon R18Weapon(const TCHAR* Kind = nullptr)
    {
        FJJReviewWeapon Weapon;
        Weapon.Name = TEXT("W");
        Weapon.Bone = TEXT("weapon_r");
        FJJReviewWeaponShape& Shape = Weapon.Shapes.AddDefaulted_GetRef();
        Shape.Name = TEXT("S");
        Shape.StartCm = R18Vector(0, 0, 0);
        Shape.EndCm = R18Vector(10, 0, 0);
        Shape.RadiusCm = 10.0;
        if (Kind)
        {
            FJJReviewWeaponHold& Hold = Weapon.Holds.AddDefaulted_GetRef();
            Hold.Name = TEXT("H");
            Hold.Kind = Kind;
            Hold.Bone = TEXT("hand_l");
            Hold.StartCm = R18Vector(0, 0, 0);
            Hold.EndCm = R18Vector(10, 0, 0);
        }
        return Weapon;
    }

    FString R18Rows(const TArray<FJJReviewCheckResult>& Rows)
    {
        TArray<FString> Lines;
        for (const FJJReviewCheckResult& Row : Rows)
        {
            Lines.Add(FString::Printf(TEXT("%s %s %s %d-%d %.2f/%.1f %s"), *Row.Check, *Row.Status, *Row.Bone.ToString(),
                Row.StartFrame, Row.EndFrame, Row.Measured, Row.Threshold, *Row.Message));
        }
        return FString::Join(Lines, TEXT("; "));
    }

    TArray<FJJReviewCheckResult> R18Of(const TArray<FJJReviewCheckResult>& Rows, const TCHAR* Check)
    {
        return Rows.FilterByPredicate([Check](const FJJReviewCheckResult& Row)
        {
            return Row.Check == Check;
        });
    }

    // Valid minimal configuration with one substitution applied by each error case.
    const FString R18Json = TEXT(R"({"schemaVersion":1,"name":"W","skeleton":"/Game/S.S","mesh":"/Game/M.M","bone":"weapon_r",
"clips":["/Game/*"],
"shapes":[{"name":"S","startCm":{"x":0},"endCm":{"x":10},"radiusCm":2}],
"holds":[{"name":"H","kind":"release","bone":"hand_l","startCm":{},"endCm":{"x":10},"maxCm":3,"releaseCm":12}]})");
}

using namespace JJAnimReviewKitR17R18TestsPrivate;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR17QuestionsTest, "JJAnimReviewKit.R17.Questions", R17R18TestFlags)

bool FJJAnimReviewR17QuestionsTest::RunTest(const FString& Parameters)
{
    const FString Output = TEXT("ClaudeTests_R17_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FString Root;
    FString Error;
    if (!TestTrue(TEXT("Output root"), FJJAnimReviewStore::ResolveOutputRoot(Output, Root, Error)))
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Root, false, true);
    };
    auto Key = [](const FString& Asset)
    {
        return JJAnimReviewModel::AssetDirectoryKey(Asset);
    };
    const FString A = R17Asset(TEXT("R17A"));
    const FString B = R17Asset(TEXT("R17B"));

    FJJReviewAnnotation Answered = R17Note(TEXT("answered"), 1);
    Answered.Replies.AddDefaulted_GetRef().Text = TEXT("yes");
    FJJReviewAnnotation Confirmed = R17Note(TEXT("confirmed"), 2);
    Confirmed.Status = TEXT("resolved");
    R17Write(Root, Key(B), B, 9, { R17Note(TEXT("b_old"), 1) });
    R17Write(Root, Key(B), B, 10, { R17Note(TEXT("b_new"), 1) });
    R17Write(Root, Key(A), A, 1, { R17Note(TEXT("a_old"), 1) });
    R17Write(Root, Key(A), A, 2, { R17Note(TEXT("a20"), 20), Answered, Confirmed, R17Note(TEXT("user"), 3, TEXT("")), R17Note(TEXT("a5"), 5) });

    // Unreadable: broken latest, missing latest, write in progress, folder/asset mismatch.
    const FString Broken = R17Asset(TEXT("R17Broken"));
    R17Write(Root, Key(Broken), Broken, 1, { R17Note(TEXT("broken_old"), 1) });
    FFileHelper::SaveStringToFile(TEXT("{broken"), *(Root / Key(Broken) / TEXT("take_2/review.json")));
    const FString Missing = R17Asset(TEXT("R17Missing"));
    R17Write(Root, Key(Missing), Missing, 1, { R17Note(TEXT("missing_old"), 1) });
    IFileManager::Get().MakeDirectory(*(Root / Key(Missing) / TEXT("take_2")), true);
    const FString Writing = R17Asset(TEXT("R17Writing"));
    R17Write(Root, Key(Writing), Writing, 1, { R17Note(TEXT("writing"), 1) });
    FFileHelper::SaveStringToFile(TEXT("existing"), *(Root / Key(Writing) / TEXT("take_1/.transaction")));
    R17Write(Root, TEXT("R17WrongFolder_000000"), R17Asset(TEXT("R17Other")), 1, { R17Note(TEXT("mismatch"), 1) });
    // No take folder at all: not counted.
    IFileManager::Get().MakeDirectory(*(Root / TEXT("R17Empty_000000")), true);

    TArray<FString> Before;
    IFileManager::Get().FindFilesRecursive(Before, *Root, TEXT("*"), true, true);

    TArray<FJJReviewBundle> Bundles;
    int32 Unreadable = 0;
    if (!TestTrue(TEXT("Scan: ") + Error, FJJAnimReviewStore::ScanLatest(Output, Bundles, Unreadable, Error)))
    {
        return false;
    }
    TestEqual(TEXT("Unreadable records"), Unreadable, 4);
    TestEqual(TEXT("Readable asset folders"), Bundles.Num(), 2);
    TArray<FString> After;
    IFileManager::Get().FindFilesRecursive(After, *Root, TEXT("*"), true, true);
    TestTrue(TEXT("The scan creates nothing"), Before.Num() == After.Num());

    TArray<FJJReviewQuestion> Questions;
    for (const FJJReviewBundle& Bundle : Bundles)
    {
        JJAnimReviewService::AppendQuestions(Bundle, Questions);
    }
    JJAnimReviewService::SortQuestions(Questions);
    if (!TestEqual(TEXT("Pending questions of the latest takes, asset then frame"), R17Ids(Questions), FString(TEXT("a5,a20,b_new"))))
    {
        return false;
    }
    TestTrue(TEXT("The entry carries its source"), Questions[2].Asset == B && Questions[2].Take == TEXT("take_10") && !Questions[2].ContentId.IsEmpty());

    TestEqual(TEXT("Next of the selected"), JJAnimReviewService::NextQuestion(Questions, A, TEXT("a5"), nullptr), 1);
    TestEqual(TEXT("Next crosses the clip"), JJAnimReviewService::NextQuestion(Questions, A, TEXT("a20"), nullptr), 2);
    TestEqual(TEXT("The end wraps"), JJAnimReviewService::NextQuestion(Questions, B, TEXT("b_new"), nullptr), 0);
    TestEqual(TEXT("Nothing selected: first of the clip"), JJAnimReviewService::NextQuestion(Questions, B, TEXT(""), nullptr), 2);
    TestEqual(TEXT("Unknown clip: first"), JJAnimReviewService::NextQuestion(Questions, R17Asset(TEXT("R17None")), TEXT(""), nullptr), 0);
    for (const int32 Removed : { 0, 1, 2 })
    {
        TArray<FJJReviewQuestion> Rest = Questions;
        const FJJReviewQuestion Last = Rest[Removed];
        Rest.RemoveAt(Removed);
        TestEqual(FString::Printf(TEXT("Just answered item %d: continue after it"), Removed),
            JJAnimReviewService::NextQuestion(Rest, Last.Asset, Last.Annotation.AnnotationId, &Last), Removed == 2 ? 0 : Removed);
    }
    TestEqual(TEXT("Empty list"), JJAnimReviewService::NextQuestion({}, A, TEXT(""), nullptr), static_cast<int32>(INDEX_NONE));
    TestTrue(TEXT("Package lookup keeps existing clips and drops missing ones"),
        JJAnimReviewEngineCompat::AnimationPackageExists(TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Idle.Tutorial_Idle"))
        && !JJAnimReviewEngineCompat::AnimationPackageExists(A));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR18ConfigTest, "JJAnimReviewKit.R18.Config", R17R18TestFlags)

bool FJJAnimReviewR18ConfigTest::RunTest(const FString& Parameters)
{
    TArray<FJJReviewWeapon> Weapons;
    FString Error;
    TestTrue(TEXT("Shipped settings load: ") + Error, JJAnimReviewEngineCompat::LoadWeaponSettings(Weapons, Error));
    TestEqual(TEXT("Both shipped weapons"), Weapons.Num(), 2);

    FJJReviewWeapon Weapon;
    if (!TestTrue(TEXT("Base parses: ") + Error, JJAnimReviewWeapons::Parse(R18Json, Weapon, Error)))
    {
        return false;
    }
    TestTrue(TEXT("Defaults"), Weapon.Holds.Num() == 1 && Weapon.Holds[0].Severity == TEXT("failed")
        && Weapon.OverlapWarningCm == 5.0 && Weapon.OverlapFailCm == 8.0 && Weapon.FloorWarningCm == 3.0);

    const TPair<const TCHAR*, const TCHAR*> Cases[] =
    {
        { TEXT("\"bone\":\"weapon_r\""), TEXT("\"bone\":\"weapon_r\",\"extra\":1") },
        { TEXT("\"radiusCm\":2}"), TEXT("\"radiusCm\":2,\"extra\":1}") },
        { TEXT("[\"/Game/*\"]"), TEXT("[]") },
        { TEXT("\"releaseCm\":12"), TEXT("\"releaseCm\":3") },
        { TEXT("\"name\":\"H\""), TEXT("\"name\":\"S\"") }
    };
    for (const auto& Case : Cases)
    {
        const FString Json = R18Json.Replace(Case.Key, Case.Value, ESearchCase::CaseSensitive);
        Error.Reset();
        TestTrue(FString::Printf(TEXT("Rejected %s: %s"), Case.Value, *Error),
            Json != R18Json && !JJAnimReviewWeapons::Parse(Json, Weapon, Error) && !Error.IsEmpty());
    }

    const FString Directory = FPaths::ProjectSavedDir() / TEXT("ClaudeR18_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Directory, false, true);
    };
    FFileHelper::SaveStringToFile(R18Json, *(Directory / TEXT("a.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    FFileHelper::SaveStringToFile(R18Json, *(Directory / TEXT("b.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    TestTrue(TEXT("Duplicate name across files names the file: ") + Error,
        !JJAnimReviewWeapons::Load(Directory, Weapons, Error) && Error.Contains(TEXT("b.json")));
    TestTrue(TEXT("A missing folder is no weapon: ") + Error,
        JJAnimReviewWeapons::Load(Directory / TEXT("none"), Weapons, Error) && Weapons.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR18ChecksTest, "JJAnimReviewKit.R18.Checks", R17R18TestFlags)

bool FJJAnimReviewR18ChecksTest::RunTest(const FString& Parameters)
{
    FJJReviewCheckContext Context;
    Context.bHasWeaponPhysicsAsset = true;
    FJJReviewBodyShape& Body = Context.WeaponBodyShapes.Add(TEXT("spine_05")).AddDefaulted_GetRef();
    // A capsule, not a sphere: the reference distance formula is only exact for two real segments.
    Body.Start = FVector(0, 0, -1);
    Body.End = FVector(0, 0, 1);
    Body.Radius = 10.0;

    auto Run = [&](const FJJReviewWeapon& Weapon, const TArray<FR18Frame>& Frames, int32 Rate)
    {
        return JJAnimReviewWeapons::Evaluate(TEXT("/Game/A.A"), { Weapon }, R18Pose(Frames, Rate), Context, 0.0);
    };

    // Hold distance: the segment lies on the weapon X axis, the hand is offset in Y.
    for (const int32 Rate : { 30, 60 })
    {
        const int32 Minimum = Rate / 10;
        for (const bool bRelease : { false, true })
        {
            const TCHAR* Kind = bRelease ? TEXT("release") : TEXT("always");
            for (const int32 Length : { Minimum - 1, Minimum })
            {
                TArray<FR18Frame> Frames;
                Frames.SetNum(Length + 2);
                for (int32 Index = 1; Index <= Length; ++Index)
                {
                    Frames[Index].HandDistance = 6.0;
                }
                const TArray<FJJReviewCheckResult> Rows = R18Of(Run(R18Weapon(Kind), Frames, Rate), TEXT("weapon_hold"));
                const bool bExpected = !bRelease || Length >= Minimum;
                TestTrue(FString::Printf(TEXT("%d fps %s %d samples: %s"), Rate, Kind, Length, *R18Rows(Rows)),
                    Rows.Num() == 1 && (bExpected
                        ? Rows[0].Status == TEXT("failed") && Rows[0].StartFrame == 1 && Rows[0].EndFrame == Length
                            && FMath::IsNearlyEqual(Rows[0].Measured, 6.0, 0.001) && Rows[0].Threshold == 3.0
                            && Rows[0].Bone == FName(TEXT("hand_l")) && Rows[0].Message == TEXT("W H | 6.0cm")
                        : Rows[0].Status == TEXT("passed")));
            }
        }
    }
    TArray<FR18Frame> Away;
    Away.SetNum(8);
    for (FR18Frame& Frame : Away)
    {
        Frame.HandDistance = 13.0;
    }
    const TArray<FJJReviewCheckResult> Released = R18Of(Run(R18Weapon(TEXT("release")), Away, 30), TEXT("weapon_hold"));
    TestTrue(TEXT("Fully released is not a finding: ") + R18Rows(Released), Released.Num() == 1 && Released[0].Status == TEXT("passed"));

    // Overlap: radius 10 + 10, so depth = 20 - distance.
    auto Overlap = [&](const TArray<double>& Depths)
    {
        TArray<FR18Frame> Frames;
        for (const double Depth : Depths)
        {
            Frames.AddDefaulted_GetRef().BodyDistance = 20.0 - Depth;
        }
        return R18Of(Run(R18Weapon(), Frames, 30), TEXT("weapon_overlap"));
    };
    const TArray<FJJReviewCheckResult> Clear = Overlap({ 4.9 });
    TestTrue(TEXT("4.9cm: ") + R18Rows(Clear), Clear.Num() == 1 && Clear[0].Status == TEXT("passed"));
    const TArray<FJJReviewCheckResult> Warn = Overlap({ 0, 5.1, 7.9, 0 });
    TestTrue(TEXT("Warning range: ") + R18Rows(Warn), Warn.Num() == 1 && Warn[0].Status == TEXT("warning") && Warn[0].Threshold == 5.0
        && Warn[0].StartFrame == 1 && Warn[0].EndFrame == 2 && Warn[0].Bone == FName(TEXT("spine_05"))
        && FMath::IsNearlyEqual(Warn[0].Measured, 7.9, 0.001));
    const TArray<FJJReviewCheckResult> Fail = Overlap({ 6, 8.1, 6 });
    TestTrue(TEXT("The peak makes the whole range failed: ") + R18Rows(Fail), Fail.Num() == 1 && Fail[0].Status == TEXT("failed")
        && Fail[0].Threshold == 8.0 && Fail[0].StartFrame == 0 && Fail[0].EndFrame == 2);

    // Floor: horizontal capsule of radius 10.
    auto Floor = [&](double Depth)
    {
        FR18Frame Frame;
        Frame.WeaponZ = 10.0 - Depth;
        return R18Of(Run(R18Weapon(), { Frame }, 30), TEXT("weapon_floor"));
    };
    const TArray<FJJReviewCheckResult> Above = Floor(2.9);
    TestTrue(TEXT("Floor 2.9cm: ") + R18Rows(Above), Above.Num() == 1 && Above[0].Status == TEXT("passed"));
    const TArray<FJJReviewCheckResult> Below = Floor(3.1);
    TestTrue(TEXT("Floor 3.1cm: ") + R18Rows(Below), Below.Num() == 1 && Below[0].Status == TEXT("warning")
        && Below[0].Bone == FName(TEXT("weapon_r")) && FMath::IsNearlyEqual(Below[0].Measured, 3.1, 0.001));

    TestTrue(TEXT("No weapon, no rows"), JJAnimReviewWeapons::Evaluate(TEXT("/Game/A.A"), {}, R18Pose({ FR18Frame() }, 30), Context, 0.0).IsEmpty());
    FJJReviewWeapon Detached = R18Weapon(TEXT("always"));
    Detached.Bone = TEXT("nothing");
    const TArray<FJJReviewCheckResult> NoBone = Run(Detached, { FR18Frame() }, 30);
    for (const TCHAR* Check : { TEXT("weapon_hold"), TEXT("weapon_overlap"), TEXT("weapon_floor") })
    {
        const TArray<FJJReviewCheckResult> Rows = R18Of(NoBone, Check);
        TestTrue(FString::Printf(TEXT("Missing attach bone %s: %s"), Check, *R18Rows(Rows)),
            Rows.Num() == 1 && Rows[0].Status == TEXT("failed") && Rows[0].Bone.IsNone() && Rows[0].Message.Contains(TEXT("nothing")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR18RealTakesTest, "JJAnimReviewKit.R18.RealTakes", R17R18TestFlags)

bool FJJAnimReviewR18RealTakesTest::RunTest(const FString& Parameters)
{
    const double Started = FPlatformTime::Seconds();
    const FString ExpectedPath = FPaths::ProjectDir() / TEXT("Docs/AI/Claude/scripts/weapon-contact/expected.json");
    FString Json;
    TArray<TSharedPtr<FJsonValue>> Records;
    if (!FFileHelper::LoadFileToString(Json, *ExpectedPath)
        || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Records))
    {
        AddInfo(TEXT("No reference results in this project: ") + ExpectedPath);
        return true;
    }
    FString Root;
    FString Error;
    TArray<FJJReviewWeapon> Settings;
    if (!TestTrue(TEXT("Root and settings: ") + Error, FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error)
        && JJAnimReviewEngineCompat::LoadWeaponSettings(Settings, Error)))
    {
        return false;
    }

    int32 Compared = 0;
    int32 Equal = 0;
    int32 Absent = 0;
    int32 NoWeapon = 0;
    int32 ExpectedRows = 0;
    int32 ActualRows = 0;
    double LargestDifference = 0.0;
    TArray<FString> Mismatches;
    TMap<FString, TStrongObjectPtr<UAnimSequence>> Animations;
    for (const TSharedPtr<FJsonValue>& Value : Records)
    {
        const TSharedPtr<FJsonObject> Record = Value->AsObject();
        const FString Asset = Record->GetStringField(TEXT("asset"));
        const int32 Take = static_cast<int32>(Record->GetNumberField(TEXT("take")));
        const FString Label = Record->GetStringField(TEXT("name")) + TEXT(" t") + FString::FromInt(Take);
        const FString Directory = Root / JJAnimReviewModel::AssetDirectoryKey(Asset) / FString::Printf(TEXT("take_%d"), Take);
        FString PoseJson;
        FString ReviewJson;
        if (!FFileHelper::LoadFileToString(PoseJson, *(Directory / TEXT("pose.json")))
            || !FFileHelper::LoadFileToString(ReviewJson, *(Directory / TEXT("review.json")))
            || !JJAnimReviewEngineCompat::AnimationPackageExists(Asset))
        {
            ++Absent;
            AddInfo(TEXT("R18 absent: ") + Label + TEXT(" ") + Asset);
            continue;
        }
        FJJReviewPoseData Pose;
        FJJReviewBundle Bundle;
        if (!JJAnimReviewModel::FromJson(PoseJson, Pose, Error) || !JJAnimReviewModel::FromJson(ReviewJson, Bundle, Error))
        {
            Mismatches.Add(Label + TEXT(": unreadable record ") + Error);
            continue;
        }
        TStrongObjectPtr<UAnimSequence>& Animation = Animations.FindOrAdd(Asset);
        if (!Animation.IsValid())
        {
            Animation.Reset(JJAnimReviewEngineCompat::LoadAnimation(Asset, Error));
        }
        if (!Animation.IsValid())
        {
            Mismatches.Add(Label + TEXT(": cannot load ") + Error);
            continue;
        }
        TArray<FJJReviewWeapon> Weapons = Settings;
        JJAnimReviewEngineCompat::FilterWeaponSettings(Animation.Get(), Asset, Weapons);
        if (Weapons.Num() != 1)
        {
            ++NoWeapon;
            Mismatches.Add(FString::Printf(TEXT("%s: %d weapons apply"), *Label, Weapons.Num()));
            continue;
        }
        const FJJReviewCheckContext Context = JJAnimReviewEngineCompat::CheckContext(Animation.Get(), Bundle.ProfileSettings, TEXT("none"), true);
        TArray<FJJReviewCheckResult> Rows = JJAnimReviewWeapons::Evaluate(Asset, Weapons, Pose, Context,
            Bundle.ProfileSettings.GroundHeightCm);
        Rows.RemoveAll([](const FJJReviewCheckResult& Row)
        {
            return Row.Status == TEXT("passed");
        });
        ++Compared;

        const TArray<TSharedPtr<FJsonValue>>& Expected = Record->GetArrayField(TEXT("results"));
        ExpectedRows += Expected.Num();
        ActualRows += Rows.Num();
        const int32 Before = Mismatches.Num();
        for (const TSharedPtr<FJsonValue>& ItemValue : Expected)
        {
            const TSharedPtr<FJsonObject> Item = ItemValue->AsObject();
            const int32 Found = Rows.IndexOfByPredicate([&Item](const FJJReviewCheckResult& Row)
            {
                return Row.Check == Item->GetStringField(TEXT("check"))
                    && Row.Bone == FName(*Item->GetStringField(TEXT("bone")))
                    && Row.Message.StartsWith(Item->GetStringField(TEXT("axis")) + TEXT(" | "))
                    && Row.StartFrame == static_cast<int32>(Item->GetNumberField(TEXT("start")))
                    && Row.EndFrame == static_cast<int32>(Item->GetNumberField(TEXT("end")));
            });
            const FString What = FString::Printf(TEXT("%s %s %s %d-%d %s %.3f/%.0f"), *Item->GetStringField(TEXT("check")),
                *Item->GetStringField(TEXT("bone")), *Item->GetStringField(TEXT("axis")),
                static_cast<int32>(Item->GetNumberField(TEXT("start"))), static_cast<int32>(Item->GetNumberField(TEXT("end"))),
                *Item->GetStringField(TEXT("status")), Item->GetNumberField(TEXT("measured")), Item->GetNumberField(TEXT("threshold")));
            if (Found == INDEX_NONE)
            {
                Mismatches.Add(Label + TEXT(": missing ") + What);
                continue;
            }
            const FJJReviewCheckResult& Row = Rows[Found];
            const double Difference = FMath::Abs(Row.Measured - Item->GetNumberField(TEXT("measured")));
            LargestDifference = FMath::Max(LargestDifference, Difference);
            if (Difference > 0.1 || Row.Status != Item->GetStringField(TEXT("status"))
                || !FMath::IsNearlyEqual(Row.Threshold, Item->GetNumberField(TEXT("threshold")), 1.e-6))
            {
                Mismatches.Add(Label + TEXT(": differs ") + What + TEXT(" got ") + R18Rows({ Row }));
            }
            Rows.RemoveAt(Found);
        }
        for (const FJJReviewCheckResult& Row : Rows)
        {
            Mismatches.Add(Label + TEXT(": extra ") + R18Rows({ Row }));
        }
        Equal += Before == Mismatches.Num() ? 1 : 0;
    }

    AddInfo(FString::Printf(TEXT("R18 real takes: records %d, compared %d, equal %d, absent %d, weapon not applied %d, expected rows %d, actual rows %d, largest difference %.4fcm, mismatch lines %d, %.1fs"),
        Records.Num(), Compared, Equal, Absent, NoWeapon, ExpectedRows, ActualRows, LargestDifference, Mismatches.Num(),
        FPlatformTime::Seconds() - Started));
    for (int32 Index = 0; Index < FMath::Min(Mismatches.Num(), 40); ++Index)
    {
        AddInfo(TEXT("R18 mismatch: ") + Mismatches[Index]);
    }
    TestEqual(TEXT("Differences from the reference script"), Mismatches.Num(), 0);
    return true;
}

#endif
