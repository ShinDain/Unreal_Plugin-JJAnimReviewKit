#include "JJAnimReviewTargetPanel.h"
#include "JJAnimReviewEngineCompat.h"
#include "Animation/AnimSequence.h"
#include "IAnimationEditor.h"
#include "EditorModeManager.h"
#include "UnrealWidget.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "PropertyCustomizationHelpers.h"
#include "AssetRegistry/AssetData.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "UObject/SoftObjectPath.h"

namespace JJAnimReviewTargetPanelCompatPrivate
{
    FText Text(const FString& Value);
    TSharedRef<SWidget> Button(const FString& Label, TFunction<void()> Action);
    TSharedRef<SWidget> Choice(const FString& Selected, const TArray<FString>& Options, TFunction<void(const FString&)> Action);
    TSharedRef<SWidget> Number(double Value, double Min, double Max, TFunction<void(double)> Action);
}

TArray<FString> SJJAnimReviewTargetPanel::PartnerSockets(const FJJReviewResolvedPartner& Partner) const
{
    TArray<FString> Result;
    if (!Partner.Data)
    {
        return Result;
    }
    auto* Asset = Cast<USkeletalMesh>(FSoftObjectPath(Partner.Data->MeshPath).TryLoad());
    if (Asset)
    {
        for (const auto* Socket : Asset->GetActiveSocketList())
        {
            if (Socket)
            {
                Result.AddUnique(Socket->SocketName.ToString());
            }
        }
        if (const auto* Skeleton = Asset->GetSkeleton())
        {
            for (const auto& Socket : Skeleton->Sockets)
            {
                if (Socket)
                {
                    Result.AddUnique(Socket->SocketName.ToString());
                }
            }
        }
        const auto& Ref = Asset->GetRefSkeleton();
        for (int32 Bone = 0; Bone < Ref.GetNum(); ++Bone)
        {
            Result.AddUnique(Ref.GetBoneName(Bone).ToString());
        }
    }
    Result.Sort();
    return Result;
}

TArray<FString> SJJAnimReviewTargetPanel::PartnerBones(int32 Index) const
{
    TArray<FString> Bones;
    if (Resolved.Partners.IsValidIndex(Index) && Resolved.Partners[Index].Data)
    {
        for (FName Bone : Resolved.Partners[Index].Data->Pose.BoneNames)
        {
            Bones.Add(Bone.ToString());
        }
    }
    return Bones;
}

void SJJAnimReviewTargetPanel::ChangePartner(const TFunction<void(FJJReviewPartner&)>& Operation, bool bPreserveWorld)
{
    if (!HasPartnerSelection())
    {
        return;
    }
    FJJReviewTargets Draft = State->Targets;
    auto& Partner = Draft.Partners[SelectedPartner];
    const FString OldName = Partner.Name;
    Operation(Partner);
    if (!Partner.Name.Equals(OldName, ESearchCase::CaseSensitive))
    {
        for (auto& Rule : Draft.DistanceRules)
        {
            if (Rule.Partner == OldName)
            {
                Rule.Partner = Partner.Name;
            }
        }
        for (auto& Box : Draft.Boxes)
        {
            if (Box.Anchor.Kind == TEXT("partner") && Box.Anchor.Partner == OldName)
            {
                Box.Anchor.Partner = Partner.Name;
            }
        }
    }
    if (Partner.Align != TEXT("offset"))
    {
        if (Partner.Align == TEXT("attach_me") && Draft.Partners.ContainsByPredicate([&](const FJJReviewPartner& Other)
        {
            return &Other != &Partner && Other.Align == TEXT("attach_me");
        }))
        {
            PlacementWarnings.Reset();
            Notify(TEXT("나를 붙이는 상대는 하나만 지정할 수 있습니다."));
            RebuildRows();
            return;
        }
        TArray<FString> Sockets;
        if (Partner.Align == TEXT("attach_to_me"))
        {
            Sockets = SocketNames(FString());
        }
        else if (Resolved.Partners.IsValidIndex(SelectedPartner))
        {
            Sockets = PartnerSockets(Resolved.Partners[SelectedPartner]);
        }
        if (Partner.Socket.IsNone() || (Partner.Align != State->Targets.Partners[SelectedPartner].Align
            && !Sockets.Contains(Partner.Socket.ToString())))
        {
            if (Sockets.IsEmpty())
            {
                PlacementWarnings.Reset();
                Notify(TEXT("부착할 소켓 또는 본이 없습니다."));
                RebuildRows();
                return;
            }
            const auto Bones = GetSelectedBones ? GetSelectedBones() : TArray<FName>();
            Partner.Socket = FName(*Sockets[0]);
            if (Partner.Align == TEXT("attach_to_me") && !Bones.IsEmpty() && Sockets.Contains(Bones[0].ToString()))
            {
                Partner.Socket = Bones[0];
            }
        }
    }
    if (bPreserveWorld)
    {
        FTransform World;
        if (GetWorldPartner(SelectedPartner, World) && SolvePartnerWorld(Draft, SelectedPartner, World))
        {
            PreserveScenePlacement(Draft, Partner.Name);
        }
        else
        {
            PlacementWarnings.Add(TEXT("상대의 화면 위치를 계산할 수 없어 기존 배치 값을 유지합니다."));
        }
    }
    Edit([&](FJJReviewTargets& Next)
    {
        Next = MoveTemp(Draft);
    });
}

void SJJAnimReviewTargetPanel::AddPartner(bool bDuplicate)
{
    if (!bLoaded || (bDuplicate && !HasPartnerSelection()))
    {
        return;
    }
    FJJReviewPartner Partner;
    if (bDuplicate)
    {
        Partner = State->Targets.Partners[SelectedPartner];
        Partner.Name = UniqueName(Partner.Name);
        if (Partner.Align == TEXT("attach_me"))
        {
            Partner.Align = TEXT("offset");
            FTransform World;
            FJJReviewPoseData Pose;
            FJJReviewSceneFrame Frame;
            FTransform Basis;
            if (GetWorldPartner(SelectedPartner, World) && LiveFrame(Resolved, Pose, Frame, Basis))
            {
                const FTransform Local = World.GetRelativeTransform(Basis);
                const FRotator Rotator = Local.Rotator();
                Partner.LocationCm = JJAnimReviewTargets::Vector(Local.GetLocation());
                Partner.RotationDegrees = JJAnimReviewTargets::Vector(FVector(Rotator.Roll, Rotator.Pitch, Rotator.Yaw));
            }
        }
    }
    else
    {
        Partner.Name = UniqueName(TEXT("Partner"));
        const double Yaw = GetForwardYaw ? GetForwardYaw() : 90.0;
        Partner.LocationCm = JJAnimReviewTargets::Vector(FRotator(0, Yaw, 0).Vector() * 100);
        Partner.RotationDegrees.Z = 180;
        PlaceInFrontOfMe(Partner.LocationCm, Partner.RotationDegrees);
    }
    Edit([&](FJJReviewTargets& Next)
    {
        SelectedPartner = Next.Partners.Add(Partner);
        Selected = INDEX_NONE;
        PendingWeapon.Reset();
        DetailsScroll.Reset();
    });
}

void SJJAnimReviewTargetPanel::RemovePartner()
{
    if (!HasPartnerSelection())
    {
        return;
    }
    FJJReviewTargets Draft = State->Targets;
    const FString Name = Draft.Partners[SelectedPartner].Name;
    Draft.Partners.RemoveAt(SelectedPartner);
    Draft.DistanceRules.RemoveAll([&](const FJJReviewDistanceRule& Rule)
    {
        return Rule.Partner == Name;
    });
    for (auto& Box : Draft.Boxes)
    {
        if (Box.Anchor.Kind == TEXT("partner") && Box.Anchor.Partner == Name)
        {
            Box.Anchor = FJJReviewAnchor();
        }
    }
    PreserveScenePlacement(Draft, Name);
    Edit([&](FJJReviewTargets& Next)
    {
        Next = MoveTemp(Draft);
        SelectedPartner = Next.Partners.IsEmpty() ? INDEX_NONE : FMath::Min(SelectedPartner, Next.Partners.Num() - 1);
        DetailsScroll.Reset();
    });
}

void SJJAnimReviewTargetPanel::AddDistanceRules()
{
    if (!HasPartnerSelection())
    {
        return;
    }
    auto Bones = GetSelectedBones ? GetSelectedBones() : TArray<FName>();
    Bones.Remove(NAME_None);
    const auto OtherBones = PartnerBones(SelectedPartner);
    if (Bones.IsEmpty() || OtherBones.IsEmpty())
    {
        Notify(TEXT("내 본을 선택하고 상대의 본을 불러오세요."));
        return;
    }
    const FIntPoint Range = GetSelectedRange ? GetSelectedRange() : FIntPoint(-1, -1);
    const auto& PartnerPose = Resolved.Partners[SelectedPartner].Data->Pose;
    const int32 Root = PartnerPose.ParentIndices.IndexOfByKey(INDEX_NONE);
    const FName RootBone = PartnerPose.BoneNames.IsValidIndex(Root) ? PartnerPose.BoneNames[Root] : FName(*OtherBones[0]);
    Edit([&](FJJReviewTargets& Next)
    {
        for (FName Bone : Bones)
        {
            auto& Rule = Next.DistanceRules.AddDefaulted_GetRef();
            Rule.Partner = Next.Partners[SelectedPartner].Name;
            Rule.MyBone = Bone;
            Rule.PartnerBone = PartnerPose.BoneNames.Contains(Bone) ? Bone : RootBone;
            Rule.StartFrame = Range.X;
            Rule.EndFrame = Range.Y;
        }
    });
}

void SJJAnimReviewTargetPanel::EditDistanceRule(int32 Index, const TFunction<void(FJJReviewDistanceRule&)>& Operation)
{
    Edit([&](FJJReviewTargets& Next)
    {
        if (Next.DistanceRules.IsValidIndex(Index))
        {
            Operation(Next.DistanceRules[Index]);
        }
    });
}

void SJJAnimReviewTargetPanel::BuildPartnerAnchorRows(const TSharedRef<SVerticalBox>& Details, const FJJReviewAnchor& Anchor)
{
    using namespace JJAnimReviewTargetPanelCompatPrivate;
    TArray<FString> Names;
    for (const auto& Partner : State->Targets.Partners)
    {
        Names.Add(Partner.Name);
    }
    const int32 Index = JJAnimReviewTargets::PartnerIndex(Resolved, Anchor.Partner);
    Details->AddSlot().AutoHeight()
    [
        Choice(Anchor.Partner, Names, [this](const FString& Name)
        {
            const int32 PartnerIndex = JJAnimReviewTargets::PartnerIndex(Resolved, Name);
            if (!Resolved.Partners.IsValidIndex(PartnerIndex))
            {
                return;
            }
            const auto Sockets = PartnerSockets(Resolved.Partners[PartnerIndex]);
            if (Sockets.IsEmpty())
            {
                Notify(TEXT("상대의 소켓 또는 본이 없습니다."));
                return;
            }
            auto Current = DisplayedAnchor();
            Current.Partner = Name;
            Current.Socket = FName(*Sockets[0]);
            ChangeAnchor(Current);
        })
    ];
    if (Resolved.Partners.IsValidIndex(Index))
    {
        Details->AddSlot().AutoHeight()
        [
            Choice(Anchor.Socket.ToString(), PartnerSockets(Resolved.Partners[Index]), [this](const FString& Name)
            {
                auto Current = DisplayedAnchor();
                Current.Socket = FName(*Name);
                ChangeAnchor(Current);
            })
        ];
    }
}

void SJJAnimReviewTargetPanel::BuildPartnerRows()
{
    using namespace JJAnimReviewTargetPanelCompatPrivate;
    Rows->AddSlot().AutoHeight()
    [
        SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth()
        [
            Button(TEXT("상대 추가"), [this]()
            {
                AddPartner(false);
            })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            Button(TEXT("상대 복제"), [this]()
            {
                AddPartner(true);
            })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            Button(TEXT("상대 삭제"), [this]()
            {
                RemovePartner();
            })
        ]
    ];
    TArray<FString> Names;
    for (const auto& Partner : State->Targets.Partners)
    {
        Names.Add(Partner.Name);
    }
    if (Names.IsEmpty())
    {
        return;
    }
    Rows->AddSlot().AutoHeight()
    [
        Choice(Names.IsValidIndex(SelectedPartner) ? Names[SelectedPartner] : TEXT("상대 선택"), Names, [this](const FString& Name)
        {
            SelectPartner(JJAnimReviewTargets::PartnerIndex(Resolved, Name));
        })
    ];
    if (!HasPartnerSelection() || !Resolved.Partners.IsValidIndex(SelectedPartner))
    {
        return;
    }
    if (const auto Pinned = Editor.Pin(); Pinned && ModeActive())
    {
        auto& Manager = Pinned->GetEditorModeManager();
        if (Manager.GetWidgetMode() == UE::Widget::WM_Scale)
        {
            Manager.SetWidgetMode(UE::Widget::WM_Translate);
        }
    }
    const auto& Partner = State->Targets.Partners[SelectedPartner];
    const auto& ResolvedPartner = Resolved.Partners[SelectedPartner];
    auto Details = SNew(SVerticalBox);
    Rows->AddSlot().AutoHeight()
    [
        SNew(SBox).MaxDesiredHeight(400)
        [
            SAssignNew(DetailsScroll, SScrollBox)
            + SScrollBox::Slot()
            [
                Details
            ]
        ]
    ];
    Details->AddSlot().AutoHeight()
    [
        SNew(SEditableTextBox).Text(Text(Partner.Name)).OnTextCommitted_Lambda([this](const FText& Value, ETextCommit::Type)
        {
            ChangePartner([&](FJJReviewPartner& Item)
            {
                Item.Name = Value.ToString();
            }, false);
        })
    ];
    Details->AddSlot().AutoHeight()
    [
        SNew(STextBlock).Text(Text(TEXT("상대 애니메이션")))
    ];
    Details->AddSlot().AutoHeight()
    [
        SNew(SObjectPropertyEntryBox).AllowedClass(UAnimSequence::StaticClass()).ObjectPath(Partner.Animation)
        .OnObjectChanged_Lambda([this](const FAssetData& Asset)
        {
            ChangePartner([&](FJJReviewPartner& Item)
            {
                Item.Animation = Asset.IsValid() ? Asset.GetSoftObjectPath().ToString() : FString();
                Item.Mesh.Reset();
            }, false);
        })
    ];
    Details->AddSlot().AutoHeight()
    [
        SNew(STextBlock).Text(Text(TEXT("상대 메시 (비우면 자동)")))
    ];
    Details->AddSlot().AutoHeight()
    [
        SNew(SObjectPropertyEntryBox).AllowedClass(USkeletalMesh::StaticClass()).ObjectPath(Partner.Mesh)
        .OnObjectChanged_Lambda([this](const FAssetData& Asset)
        {
            ChangePartner([&](FJJReviewPartner& Item)
            {
                Item.Mesh = Asset.IsValid() ? Asset.GetSoftObjectPath().ToString() : FString();
            }, false);
        })
    ];
    if (Partner.Mesh.IsEmpty() && ResolvedPartner.Data)
    {
        Details->AddSlot().AutoHeight()
        [
            SNew(STextBlock).Text(Text(TEXT("자동: ") + FSoftObjectPath(ResolvedPartner.Data->MeshPath).GetAssetName())).AutoWrapText(true)
        ];
    }
    Details->AddSlot().AutoHeight()
    [
        SNew(STextBlock).Text(Text(TEXT("시작 시각 차이 (초)")))
    ];
    Details->AddSlot().AutoHeight()
    [
        Number(Partner.StartOffsetSeconds, -600, 600, [this](double Value)
        {
            ChangePartner([&](FJJReviewPartner& Item)
            {
                Item.StartOffsetSeconds = Value;
            }, false);
        })
    ];
    const TArray<FString> Alignments = {TEXT("시작 위치 차이"), TEXT("상대를 내 소켓에"), TEXT("나를 상대 소켓에")};
    const TArray<FString> Keys = {TEXT("offset"), TEXT("attach_to_me"), TEXT("attach_me")};
    const int32 AlignIndex = Keys.IndexOfByKey(Partner.Align);
    Details->AddSlot().AutoHeight()
    [
        Choice(Alignments[FMath::Max(0, AlignIndex)], Alignments, [this, Alignments, Keys](const FString& Value)
        {
            ChangePartner([&](FJJReviewPartner& Item)
            {
                Item.Align = Keys[Alignments.IndexOfByKey(Value)];
            }, true);
        })
    ];
    if (Partner.Align != TEXT("offset"))
    {
        const auto Sockets = Partner.Align == TEXT("attach_to_me") ? SocketNames(FString()) : PartnerSockets(ResolvedPartner);
        Details->AddSlot().AutoHeight()
        [
            Choice(Partner.Socket.ToString(), Sockets, [this](const FString& Value)
            {
                ChangePartner([&](FJJReviewPartner& Item)
                {
                    Item.Socket = FName(*Value);
                }, true);
            })
        ];
        Details->AddSlot().AutoHeight()
        [
            SNew(SCheckBox).IsChecked(Partner.bPositionOnly ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
            .OnCheckStateChanged_Lambda([this](ECheckBoxState Value)
            {
                ChangePartner([&](FJJReviewPartner& Item)
                {
                    Item.bPositionOnly = Value == ECheckBoxState::Checked;
                }, true);
            })
            [
                SNew(STextBlock).Text(Text(TEXT("위치만 따라가기")))
            ]
        ];
    }
    const TCHAR* FieldLabels[] = {TEXT("위치 cm"), TEXT("회전 roll/pitch/yaw"), TEXT("캡슐 → 메시 위치 cm"), TEXT("캡슐 → 메시 회전")};
    FJJReviewVector FJJReviewPartner::* Members[] = {&FJJReviewPartner::LocationCm, &FJJReviewPartner::RotationDegrees,
        &FJJReviewPartner::MeshLocationCm, &FJJReviewPartner::MeshRotationDegrees};
    for (int32 Field = 0; Field < (Partner.Align == TEXT("offset") ? 2 : 4); ++Field)
    {
        auto Row = SNew(SHorizontalBox);
        Row->AddSlot().AutoWidth()
        [
            SNew(STextBlock).Text(Text(FieldLabels[Field]))
        ];
        const auto Member = Members[Field];
        double FJJReviewVector::* Axes[] = {&FJJReviewVector::X, &FJJReviewVector::Y, &FJJReviewVector::Z};
        for (auto Axis : Axes)
        {
            Row->AddSlot().FillWidth(1)
            [
                Number((Partner.*Member).*Axis, -1.e12, 1.e12, [this, Member, Axis](double Value)
                {
                    ChangePartner([&](FJJReviewPartner& Item)
                    {
                        (Item.*Member).*Axis = Value;
                    }, false);
                })
            ];
        }
        Details->AddSlot().AutoHeight()
        [
            Row
        ];
    }
    if (!ResolvedPartner.Error.IsEmpty())
    {
        Details->AddSlot().AutoHeight()
        [
            SNew(STextBlock).Text(Text(ResolvedPartner.Error)).AutoWrapText(true)
        ];
    }
    Details->AddSlot().AutoHeight()
    [
        Button(TEXT("거리 조건 추가"), [this]()
        {
            AddDistanceRules();
        })
    ];
    const auto OtherBones = PartnerBones(SelectedPartner);
    TArray<FString> MyBones;
    if (const auto* Preview = Mesh())
    {
        if (const auto* Asset = Preview->GetSkeletalMeshAsset())
        {
            const auto& Ref = Asset->GetRefSkeleton();
            for (int32 Bone = 0; Bone < Ref.GetNum(); ++Bone)
            {
                MyBones.Add(Ref.GetBoneName(Bone).ToString());
            }
        }
    }
    for (int32 Index = 0; Index < State->Targets.DistanceRules.Num(); ++Index)
    {
        const auto& Rule = State->Targets.DistanceRules[Index];
        if (Rule.Partner != Partner.Name)
        {
            continue;
        }
        Details->AddSlot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1)
            [
                Choice(Rule.MyBone.ToString(), MyBones, [this, Index](const FString& Value)
                {
                    EditDistanceRule(Index, [&](FJJReviewDistanceRule& Item)
                    {
                        Item.MyBone = FName(*Value);
                    });
                })
            ]
            + SHorizontalBox::Slot().FillWidth(1)
            [
                Choice(Rule.PartnerBone.ToString(), OtherBones, [this, Index](const FString& Value)
                {
                    EditDistanceRule(Index, [&](FJJReviewDistanceRule& Item)
                    {
                        Item.PartnerBone = FName(*Value);
                    });
                })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                Button(TEXT("삭제"), [this, Index]()
                {
                    Edit([&](FJJReviewTargets& Next)
                    {
                        Next.DistanceRules.RemoveAt(Index);
                    });
                })
            ]
        ];
        Details->AddSlot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(STextBlock).Text(Text(TEXT("구간 (-1 전체)")))
            ]
            + SHorizontalBox::Slot().FillWidth(1)
            [
                Number(Rule.StartFrame, -1, MAX_int32, [this, Index](double Value)
                {
                    EditDistanceRule(Index, [&](FJJReviewDistanceRule& Item)
                    {
                        Item.StartFrame = FMath::RoundToInt(Value);
                        Item.EndFrame = Item.StartFrame == -1 ? -1 : FMath::Max(Item.StartFrame, Item.EndFrame);
                    });
                })
            ]
            + SHorizontalBox::Slot().FillWidth(1)
            [
                Number(Rule.EndFrame, -1, MAX_int32, [this, Index](double Value)
                {
                    EditDistanceRule(Index, [&](FJJReviewDistanceRule& Item)
                    {
                        Item.EndFrame = FMath::RoundToInt(Value);
                        Item.StartFrame = Item.EndFrame == -1 ? -1 : FMath::Clamp(Item.StartFrame, 0, Item.EndFrame);
                    });
                })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(STextBlock).Text(Text(TEXT("최대 cm")))
            ]
            + SHorizontalBox::Slot().FillWidth(1)
            [
                Number(Rule.MaxCm, 0, 1000, [this, Index](double Value)
                {
                    EditDistanceRule(Index, [&](FJJReviewDistanceRule& Item)
                    {
                        Item.MaxCm = Value;
                    });
                })
            ]
        ];
    }
}
