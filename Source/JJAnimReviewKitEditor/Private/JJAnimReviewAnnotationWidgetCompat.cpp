#include "JJAnimReviewEngineCompat.h"

#include "JJAnimReviewComparison.h"
#include "JJAnimReviewEditing.h"
#include "JJAnimReviewService.h"
#include "JJAnimReviewTargetPanel.h"
#include "JJAnimReviewStore.h"
#include "JJAnimReviewNotes.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewNoteInput.h"
#include "Containers/Ticker.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "HAL/PlatformProcess.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "IAnimationEditor.h"
#include "IPersonaToolkit.h"
#include "IPersonaPreviewScene.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Engine/SkinnedAsset.h"
#include "Components/LineBatchComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/STextComboBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Engine/SkeletalMesh.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "LODSyncInterface.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "UObject/StrongObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogJJAnimReviewDrafts, Log, All);

namespace JJAnimReviewAnnotationWidgetCompatPrivate
{
    const FName TabId(TEXT("JJAnimReview.Annotations"));
    TArray<TWeakPtr<SDockTab>> Tabs;
    TArray<TWeakPtr<FTabManager>> Managers;

    bool OpenAnnotations(TWeakPtr<IAnimationEditor> Editor, const FJJReviewQuestion* Question);

    TSharedPtr<IAnimationEditor> FindOrOpenAnimationEditor(UAnimSequence* Animation)
    {
        auto* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
        if (!Subsystem)
        {
            return nullptr;
        }

        IAssetEditorInstance* Instance = Subsystem->FindEditorForAsset(Animation, true);
        if (!Instance && Subsystem->OpenEditorForAsset(Animation))
        {
            Instance = Subsystem->FindEditorForAsset(Animation, true);
        }
        // A68: this toolkit name identifies the engine's public IAnimationEditor interface.
        if (!Instance || Instance->GetEditorName() != FName(TEXT("AnimationEditor")))
        {
            return nullptr;
        }
        auto* Toolkit = static_cast<IAnimationEditor*>(Instance);
        return StaticCastSharedRef<IAnimationEditor>(Toolkit->AsShared());
    }

    struct FDraftInput
    {
        FString Asset;
        FString Key;
        FString BaseText;
        bool bNeedsSave = false;
    };

    class SAnnotations : public SCompoundWidget
    {
    public:
        SLATE_BEGIN_ARGS(SAnnotations)
        {
        }
            SLATE_ARGUMENT(TWeakPtr<IAnimationEditor>, Editor)
        SLATE_END_ARGS()

        void Construct(const FArguments& Args)
        {
            Editor = Args._Editor;
            ChildSlot
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().FillHeight(1)
                [
                    SNew(SScrollBox)
                    + SScrollBox::Slot().AutoSize()
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth()
                        [
                            SNew(SButton).Text(FText::FromString(TEXT("새로고침"))).ToolTipText(FText::FromString(TEXT("기본 출력 폴더의 최신 리뷰를 편집합니다. 추가는 현재 프레임·선택 본을 사용합니다."))).OnClicked_Lambda([this]()
                            {
                                Refresh();
                                if (TargetPanel.IsValid())
                                {
                                    TargetPanel->Reload(true);
                                }
                                return FReply::Handled();
                            })
                        ]
                        + SHorizontalBox::Slot().AutoWidth()
                        [
                            SNew(SCheckBox).IsChecked(ECheckBoxState::Checked)
                            .OnCheckStateChanged_Lambda([this](ECheckBoxState Value)
                            {
                                bNotes = Value == ECheckBoxState::Checked;
                                SyncDrawing();
                            })
                            [
                                SNew(STextBlock).Text(FText::FromString(TEXT("주석 표시 ±2f")))
                            ]
                        ]
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth()
                        [
                            SNew(SCheckBox).IsChecked(ECheckBoxState::Unchecked)
                            .OnCheckStateChanged_Lambda([this](ECheckBoxState Value)
                            {
                                bGhost = Value == ECheckBoxState::Checked;
                                if (!bGhost)
                                {
                                    LastGhostMessage.Reset();
                                }
                                LoadGhost();
                            })
                            [
                                SNew(STextBlock).Text(FText::FromString(TEXT("이전 테이크 고스트")))
                            ]
                        ]
                        + SHorizontalBox::Slot().FillWidth(1)
                        [
                            SAssignNew(GhostTake, STextComboBox).OptionsSource(&GhostTakes)
                            .OnSelectionChanged_Lambda([this](TSharedPtr<FString> Choice, ESelectInfo::Type)
                            {
                                if (bRefreshing)
                                {
                                    return;
                                }
                                if (Choice.IsValid() && GhostTakes.Contains(Choice))
                                {
                                    if (Choice != SelectedGhostTake)
                                    {
                                        LastGhostMessage.Reset();
                                    }
                                    SelectedGhostTake = Choice;
                                    LoadGhost();
                                }
                            })
                        ]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0)
                        [
                            SNew(STextBlock).Text(FText::FromString(TEXT("고스트 옆 간격(cm)")))
                        ]
                        + SHorizontalBox::Slot().AutoWidth()
                        [
                            SNew(SSpinBox<double>)
                            .MinValue(-500.0).MaxValue(500.0)
                            .MinSliderValue(-500.0).MaxSliderValue(500.0).Delta(10.0)
                            .Value_Lambda([this]()
                            {
                                return GhostSpacingCm;
                            })
                            .OnValueChanged_Lambda([this](double Value)
                            {
                                GhostSpacingCm = FMath::Clamp(Value, -500.0, 500.0);
                            })
                        ]
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        SNew(SSeparator)
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        BuildNoteTools()
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        SNew(SSeparator)
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        BuildBrief()
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        BuildQuestions()
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        SNew(STextBlock)
                        .Text_Lambda([this]()
                        {
                            return FText::FromString(FString::Printf(TEXT("AI 확인 요청 %d개"), PendingNoteCount));
                        })
                        .Visibility_Lambda([this]()
                        {
                            return PendingNoteCount > 0 ? EVisibility::Visible : EVisibility::Collapsed;
                        })
                    ]
                    // SScrollBox sizes and scrolls by desired heights, so the list asks for 160 and still fills any spare room.
                    + SScrollBox::Slot().FillSize(1)
                    [
                        SNew(SBox).HeightOverride(160)
                        [
                            SAssignNew(Rows, SScrollBox)
                        ]
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        SNew(SSeparator)
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        SAssignNew(DraftRows, SVerticalBox)
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        SAssignNew(Text, SJJAnimReviewNoteInput).HintText(FText::FromString(TEXT("주석 텍스트")))
                        .Status([this](const FString& Message)
                        {
                            Status->SetText(FText::FromString(Message));
                        })
                        .Changed([this]()
                        {
                            DraftChanged(NoteDraft);
                        })
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        BuildDraftNotice(false)
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        BuildRangeTools()
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().AutoWidth()
                        [
                            SNew(SButton).Text(FText::FromString(TEXT("현재 위치에 추가"))).OnClicked_Lambda([this]()
                            {
                                Write(TEXT("add"), false);
                                return FReply::Handled();
                            })
                        ]
                        + SHorizontalBox::Slot().AutoWidth()
                        [
                            SNew(SButton).Text_Lambda([this]()
                            {
                                return FText::FromString(JJAnimReviewEditing::EditTarget(Selected) == EJJReviewEditTarget::Append
                                    ? TEXT("답변 저장") : TEXT("글 수정"));
                            }).IsEnabled_Lambda([this]()
                            {
                                return !Selected.AnnotationId.IsEmpty();
                            }).OnClicked_Lambda([this]()
                            {
                                const auto Target = JJAnimReviewEditing::EditTarget(Selected);
                                Write(Target == EJJReviewEditTarget::First ? TEXT("update") : TEXT("reply"), false);
                                return FReply::Handled();
                            })
                        ]
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        SNew(SExpandableArea).InitiallyCollapsed(true)
                        .HeaderContent()
                        [
                            SNew(STextBlock).Text(FText::FromString(TEXT("고급")))
                        ]
                        .BodyContent()
                        [
                            SNew(SVerticalBox)
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(SButton).Text(FText::FromString(TEXT("포즈 지시 저장"))).OnClicked_Lambda([this]()
                                {
                                    Write(TEXT("add"), true);
                                    return FReply::Handled();
                                })
                            ]
                            + SVerticalBox::Slot().AutoHeight()
                            [
                                SNew(SButton).Text(FText::FromString(TEXT("본 수정 초기화"))).OnClicked_Lambda([this]()
                                {
                                    const auto Scene = GetScene();
                                    FString Message;
                                    if (JJAnimReviewEngineCompat::ResetPreviewBones(
                                        Scene ? Scene->GetPreviewMeshComponent() : nullptr, Message))
                                    {
                                        Scene->InvalidateViews();
                                    }
                                    Status->SetText(FText::FromString(Message));
                                    return FReply::Handled();
                                })
                            ]
                        ]
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        SNew(SBox).MaxDesiredHeight(120)
                        [
                            SAssignNew(Attachments, SScrollBox)
                        ]
                    ]
                    + SScrollBox::Slot().AutoSize()
                    [
                        SAssignNew(TargetPanel, SJJAnimReviewTargetPanel).Editor(Editor)
                        .SelectedBones([this]()
                        {
                            return ExpandedSelection();
                        })
                        .SelectedRange([this]()
                        {
                            return bRangeFromSelection ? FIntPoint(-1, -1) : FIntPoint(StartFrame, FinishFrame);
                        })
                        .ForwardYaw([this]()
                        {
                            return bLoaded && !Bundle.bEstimatedProfile ? Bundle.ProfileSettings.ForwardYawOffset : FJJReviewCaptureSettings().ForwardYawOffset;
                        })
                        .Status([this](const FString& Message)
                        {
                            Status->SetText(FText::FromString(Message));
                        })
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SAssignNew(Status, STextBlock).AutoWrapText(true)
                ]
            ];
            if (const auto Scene = GetScene())
            {
                // A18: public selection event broadcasts the complete selected-name array.
                BoundScene = Scene;
                SelectionHandle = Scene->RegisterOnSelectedBonesChanged(FOnSelectedBonesChanged::CreateSP(this, &SAnnotations::BonesChanged));
                Scene->RegisterOnAnimChanged(FOnAnimChanged::CreateSP(this, &SAnnotations::AnimationChanged));
                Scene->RegisterOnPreviewMeshChanged(FOnPreviewMeshChanged::CreateSP(this, &SAnnotations::MeshChanged));
                if (const auto* Mesh = Scene->GetPreviewMeshComponent())
                {
                    const int32 Index = Scene->GetSelectedBoneIndex();
                    if (Index >= 0 && Index < Mesh->GetNumBones())
                    {
                        SelectedBones.Add(Mesh->GetBoneName(Index));
                    }
                }
            }
            Refresh();
            ScanQuestions();
            TargetPanel->Reload(false);
        }

        void CloseTargets()
        {
            if (TargetPanel.IsValid())
            {
                TargetPanel->Close();
            }
        }

        void Close()
        {
            DraftIssue.Reset();
            FlushDrafts();
            if (!DraftIssue.IsEmpty())
            {
                UE_LOG(LogJJAnimReviewDrafts, Warning, TEXT("%s"), *DraftIssue);
                DraftIssue.Reset();
            }
            CloseTargets();
        }

        virtual ~SAnnotations() override
        {
            Close();
            RestoreWeight();
            StopDrawing();
            if (const auto Scene = BoundScene.Pin())
            {
                Scene->UnregisterOnSelectedBonesChanged(SelectionHandle);
                Scene->UnregisterOnAnimChanged(this);
                Scene->UnregisterOnPreviewMeshChanged(this);
            }
        }

        TSharedRef<SWidget> BuildRangeTools()
        {
            return SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("시작=현재 프레임"))).OnClicked_Lambda([this]()
                        {
                            StartFrame = CurrentFrame();
                            FinishFrame = FMath::Max(StartFrame, FinishFrame);
                            bRangeFromSelection = false;
                            DraftRangeChanged();
                            return FReply::Handled();
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("끝=현재 프레임"))).OnClicked_Lambda([this]()
                        {
                            FinishFrame = CurrentFrame();
                            if (StartFrame == INDEX_NONE)
                            {
                                StartFrame = FinishFrame;
                            }
                            bRangeFromSelection = false;
                            DraftRangeChanged();
                            return FReply::Handled();
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("단일 프레임"))).OnClicked_Lambda([this]()
                        {
                            StartFrame = INDEX_NONE;
                            FinishFrame = INDEX_NONE;
                            DraftRangeChanged();
                            bRangeFromSelection = false;
                            return FReply::Handled();
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(STextBlock).Text_Lambda([this]()
                        {
                            if (StartFrame == INDEX_NONE)
                            {
                                return FText::FromString(TEXT("현재 프레임"));
                            }
                            const FString Range = FString::Printf(TEXT("%d–%df"), StartFrame, FinishFrame);
                            return FText::FromString(bRangeFromSelection
                                ? TEXT("수정: ") + Range + TEXT(" / 추가: 현재 프레임") : Range);
                        })
                    ]
                ]
                ;
        }

        TSharedRef<SWidget> BuildNoteTools()
        {
            Sides =
            {
                MakeShared<FString>(TEXT("가운데")), MakeShared<FString>(TEXT("왼쪽")), MakeShared<FString>(TEXT("오른쪽"))
            };
            return SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SAssignNew(GroupStatus, STextBlock).AutoWrapText(true)
                    .Visibility_Lambda([this]()
                    {
                        return GroupStatus->GetText().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
                    })
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SCheckBox).OnCheckStateChanged_Lambda([this](ECheckBoxState Value)
                    {
                        bGroups = Value == ECheckBoxState::Checked;
                        SyncDrawing();
                    })
                    [
                        SNew(STextBlock).Text(FText::FromString(TEXT("그룹 표시")))
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1)
                    [
                        SAssignNew(GroupChoice, STextComboBox).OptionsSource(&GroupChoices)
                        .OnSelectionChanged_Lambda([this](TSharedPtr<FString> Choice, ESelectInfo::Type)
                        {
                            ChosenGroup = Choice;
                            if (const auto* Group = FindGroup())
                            {
                                GroupName->SetText(FText::FromString(Group->Name));
                                int32 SideIndex = 0;
                                if (Group->Side == TEXT("left"))
                                {
                                    SideIndex = 1;
                                }
                                else if (Group->Side == TEXT("right"))
                                {
                                    SideIndex = 2;
                                }
                                GroupSide->SetSelectedItem(Sides[SideIndex]);
                            }
                            if (!bRefreshing)
                            {
                                ShowWeight();
                                SyncDrawing();
                            }
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("그룹 삭제"))).OnClicked_Lambda([this]()
                        {
                            SaveGroup(TEXT("delete"));
                            return FReply::Handled();
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("기본 그룹 복원"))).OnClicked_Lambda([this]()
                        {
                            RestoreGroups();
                            return FReply::Handled();
                        })
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1)
                    [
                        SAssignNew(GroupName, SEditableTextBox).HintText(FText::FromString(TEXT("그룹 이름")))
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SAssignNew(GroupSide, STextComboBox).OptionsSource(&Sides).InitiallySelectedItem(Sides[0])
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("선택 본으로 그룹 저장"))).OnClicked_Lambda([this]()
                        {
                            SaveGroup(TEXT("save"));
                            return FReply::Handled();
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("이름 변경"))).OnClicked_Lambda([this]()
                        {
                            SaveGroup(TEXT("rename"));
                            return FReply::Handled();
                        })
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SCheckBox).OnCheckStateChanged_Lambda([this](ECheckBoxState Value)
                        {
                            bChildren = Value == ECheckBoxState::Checked;
                            ShowWeight();
                            SyncDrawing();
                        })
                        [
                            SNew(STextBlock).Text(FText::FromString(TEXT("자식 본 포함")))
                        ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SCheckBox).IsChecked_Lambda([this]()
                        {
                            return bPaintSelection ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                        }).OnCheckStateChanged_Lambda([this](ECheckBoxState Value)
                        {
                            bPaintSelection = Value == ECheckBoxState::Checked;
                            ShowWeight();
                            SyncDrawing();
                        })
                        [
                            SNew(STextBlock).Text(FText::FromString(TEXT("선택 그룹 메시 칠하기")))
                        ]
                    ]
                ];
        }

        int32 CurrentFrame() const
        {
            const auto Scene = GetScene();
            const auto* Anim = Animation();
            const auto* Mesh = Scene ? Scene->GetPreviewMeshComponent() : nullptr;
            return Anim && Mesh && Mesh->GetSingleNodeInstance()
                ? FMath::RoundToInt(Mesh->GetSingleNodeInstance()->GetCurrentTime() * Anim->GetSamplingFrameRate().AsDecimal()) : 0;
        }

        const FJJReviewBoneGroup* FindGroup() const
        {
            return ChosenGroup.IsValid() ? Groups.FindByPredicate([this](const auto& Group)
            {
                return Group.Name == *ChosenGroup;
            }) : nullptr;
        }

        void BonesChanged(const TArray<FName>& Names, ESelectInfo::Type)
        {
            if (SelectedBones == Names)
            {
                return;
            }
            SelectedBones = Names;
            SelectedBones.Remove(NAME_None);
            const FString Side = JJAnimReviewNotes::InferSide(SelectedBones);
            if (Side == TEXT("left"))
            {
                GroupSide->SetSelectedItem(Sides[1]);
            }
            else if (Side == TEXT("right"))
            {
                GroupSide->SetSelectedItem(Sides[2]);
            }
            else
            {
                GroupSide->SetSelectedItem(Sides[0]);
            }
            ShowWeight();
            SyncDrawing();
        }

        void AnimationChanged(UAnimationAsset*)
        {
            bPaintDirty = true;
            bPaintSelection = false;
            RestoreWeight();
            StopDrawing();
            SelectedBones.Reset();
            Refresh();
            if (TargetPanel.IsValid())
            {
                TargetPanel->AnimationChanged();
            }
        }

        void MeshChanged(USkeletalMesh*, USkeletalMesh*)
        {
            bPaintDirty = true;
            bPaintSelection = false;
            RestoreWeight();
            StopDrawing();
            SelectedBones.Reset();
            Refresh();
            if (TargetPanel.IsValid())
            {
                TargetPanel->MeshChanged();
            }
        }

        TArray<FName> ExpandedSelection() const
        {
            TArray<FName> Names;
            TArray<int32> Parents;
            JJAnimReviewEngineCompat::SkeletonBones(Animation(), Names, Parents);
            TArray<FName> Result = SelectedBones;
            if (bChildren)
            {
                for (int32 Index = 0; Index < Names.Num(); ++Index)
                {
                    int32 Parent = Parents[Index];
                    while (Names.IsValidIndex(Parent))
                    {
                        if (SelectedBones.Contains(Names[Parent]))
                        {
                            Result.AddUnique(Names[Index]);
                            break;
                        }
                        Parent = Parents[Parent];
                    }
                }
            }
            return Result;
        }

        void LoadGroups()
        {
            const FString PreviousGroup = ChosenGroup.IsValid() ? *ChosenGroup : FString();
            ChosenGroup.Reset();
            GroupChoices.Reset();
            GroupChoices.Add(MakeShared<FString>(TEXT("선택 본 (단일/여러 본)")));
            FString Error;
            bool bMatched = false;
            bGroupsValid = JJAnimReviewEngineCompat::LoadBoneGroups(Animation(), UserGroups, Groups, bMatched, Error);
            for (const auto& Group : Groups)
            {
                if (!Group.Bones.IsEmpty())
                {
                    GroupChoices.Add(MakeShared<FString>(Group.Name));
                }
            }
            GroupChoice->RefreshOptions();
            GroupChoice->SetSelectedItem(GroupChoices[0]);
            for (const auto& Choice : GroupChoices)
            {
                if (*Choice == PreviousGroup)
                {
                    GroupChoice->SetSelectedItem(Choice);
                    break;
                }
            }
            if (!bGroupsValid || !bMatched)
            {
                GroupStatus->SetText(FText::FromString(bGroupsValid ? TEXT("마네킹 기준 본 12/16 미만: 기본 템플릿 미적용. 사용자 그룹을 만드세요.") : Error));
            }
            else
            {
                GroupStatus->SetText(FText::GetEmpty());
            }
        }

        void SaveGroup(const FString& Operation)
        {
            if (!bGroupsValid)
            {
                Status->SetText(FText::FromString(TEXT("그룹 파일 오류를 해결한 뒤 새로고침하세요.")));
                return;
            }
            const auto* Existing = FindGroup();
            if (Operation != TEXT("save") && !Existing)
            {
                Status->SetText(FText::FromString(TEXT("그룹을 먼저 선택하세요.")));
                return;
            }
            FJJReviewBoneGroup Group;
            Group.Name = GroupName->GetText().ToString().TrimStartAndEnd();
            Group.Side = TEXT("center");
            if (GroupSide->GetSelectedItem() == Sides[1])
            {
                Group.Side = TEXT("left");
            }
            else if (GroupSide->GetSelectedItem() == Sides[2])
            {
                Group.Side = TEXT("right");
            }
            if (Operation == TEXT("save"))
            {
                Group.Bones = ExpandedSelection();
            }
            const FString RequestedName = Group.Name;
            TArray<FName> Names;
            TArray<int32> Parents;
            JJAnimReviewEngineCompat::SkeletonBones(Animation(), Names, Parents);
            bool bMatched = false;
            const auto Template = JJAnimReviewNotes::MannequinTemplate(Names, Parents, bMatched);
            EJJReviewGroupOperation ChangeOperation = EJJReviewGroupOperation::Save;
            if (Operation == TEXT("rename"))
            {
                ChangeOperation = EJJReviewGroupOperation::Rename;
            }
            else if (Operation == TEXT("delete"))
            {
                ChangeOperation = EJJReviewGroupOperation::Delete;
            }
            const auto Change = JJAnimReviewNotes::ChangeGroup(UserGroups, Template, Groups,
                Existing ? Existing->Name : FString(), Group, ChangeOperation);
            if (Change.bNoOp)
            {
                return;
            }
            if (!Change.Error.IsEmpty())
            {
                Status->SetText(FText::FromString(Change.Error));
                return;
            }
            FString Error;
            if (!JJAnimReviewEngineCompat::SaveBoneGroups(Animation(), Change.UserGroups, Error))
            {
                Status->SetText(FText::FromString(Error));
                return;
            }
            LoadGroups();
            for (const auto& Choice : GroupChoices)
            {
                if (*Choice == Change.FinalName && Operation != TEXT("delete"))
                {
                    GroupChoice->SetSelectedItem(Choice);
                    break;
                }
            }
            ShowWeight();
            SyncDrawing();
            Status->SetText(FText::FromString(Change.FinalName != RequestedName
                ? TEXT("이름 중복으로 새 그룹 저장: ") + Change.FinalName : TEXT("그룹 변경 저장됨")));
        }

        void RestoreGroups()
        {
            if (!bGroupsValid)
            {
                Status->SetText(FText::FromString(TEXT("그룹 파일 오류를 해결한 뒤 새로고침하세요.")));
                return;
            }
            TArray<FName> Names;
            TArray<int32> Parents;
            JJAnimReviewEngineCompat::SkeletonBones(Animation(), Names, Parents);
            bool bMatched = false;
            const auto Template = JJAnimReviewNotes::MannequinTemplate(Names, Parents, bMatched);
            const auto Changed = JJAnimReviewNotes::RestoreDefaultGroups(UserGroups, Template);
            if (Changed.Num() == UserGroups.Num())
            {
                Status->SetText(FText::FromString(TEXT("숨긴 기본 그룹이 없습니다.")));
                return;
            }
            FString Error;
            if (!JJAnimReviewEngineCompat::SaveBoneGroups(Animation(), Changed, Error))
            {
                Status->SetText(FText::FromString(Error));
                return;
            }
            LoadGroups();
            ShowWeight();
            SyncDrawing();
            Status->SetText(FText::FromString(TEXT("숨긴 기본 그룹을 복원했습니다.")));
        }

        bool IsDraftDirty(const FDraftInput& Input, const SJJAnimReviewNoteInput& Widget) const
        {
            return !Input.Asset.IsEmpty() && !Widget.GetText().ToString().Equals(Input.BaseText, ESearchCase::CaseSensitive);
        }

        void DraftChanged(FDraftInput& Input)
        {
            if (Input.Asset.IsEmpty())
            {
                return;
            }
            Input.bNeedsSave = true;
            if (!DraftTimer.IsValid())
            {
                // A64: one game-thread callback, scheduled from the first edit in a burst.
                DraftTimer = FTSTicker::GetCoreTicker().AddTicker(
                    FTickerDelegate::CreateSP(this, &SAnnotations::SaveDraftsDeferred), 1.0f);
            }
        }

        void DraftRangeChanged()
        {
            if (IsDraftDirty(NoteDraft, *Text))
            {
                NoteDraft.bNeedsSave = true;
            }
        }

        void CancelDraftTimer()
        {
            if (DraftTimer.IsValid())
            {
                FTSTicker::GetCoreTicker().RemoveTicker(DraftTimer);
                DraftTimer.Reset();
            }
        }

        bool SaveDraftsDeferred(float)
        {
            DraftTimer.Reset();
            FlushDrafts();
            ShowDraftIssue();
            return false;
        }

        void ReportDraftIssue(const FString& Issue)
        {
            if (!Issue.IsEmpty())
            {
                DraftIssue = Issue;
                Status->SetText(FText::FromString(Issue));
            }
        }

        void ShowDraftIssue()
        {
            if (!DraftIssue.IsEmpty())
            {
                const FString Current = Status->GetText().ToString();
                if (!Current.IsEmpty() && Current != DraftIssue)
                {
                    Status->SetText(FText::FromString(Current + TEXT("\n") + DraftIssue));
                }
                DraftIssue.Reset();
            }
        }

        void SetCachedDraft(const FJJReviewDraft& Draft)
        {
            if (Draft.Text.IsEmpty())
            {
                Drafts.Remove(Draft.Key);
            }
            else
            {
                Drafts.Add(Draft.Key, Draft);
            }
        }

        bool ForgetPendingDraft(const FString& DraftAsset, const FString& Key)
        {
            if (auto* Records = PendingDrafts.Find(DraftAsset))
            {
                const bool bRemoved = Records->Remove(Key) > 0;
                if (Records->IsEmpty())
                {
                    PendingDrafts.Remove(DraftAsset);
                }
                return bRemoved;
            }
            return false;
        }

        bool PersistDraft(const FString& DraftAsset, const FJJReviewDraft& Draft, bool bKeepForRetry)
        {
            FString Error;
            const bool bSaved = JJAnimReviewService::SaveDraft(DraftAsset, Draft, Error);
            ReportDraftIssue(Error);
            if (bSaved)
            {
                ForgetPendingDraft(DraftAsset, Draft.Key);
            }
            else if (bKeepForRetry)
            {
                PendingDrafts.FindOrAdd(DraftAsset).Add(Draft.Key, Draft);
            }
            if ((bSaved || bKeepForRetry) && DraftAsset == Asset)
            {
                SetCachedDraft(Draft);
            }
            return bSaved;
        }

        bool FlushDraftInput(FDraftInput& Input, const SJJAnimReviewNoteInput& Widget, bool bSwitching)
        {
            if (!Input.bNeedsSave)
            {
                return true;
            }
            FJJReviewDraft Draft;
            Draft.Key = Input.Key;
            Draft.BaseText = Input.BaseText;
            const FString CurrentText = Widget.GetText().ToString();
            if (!CurrentText.Equals(Input.BaseText, ESearchCase::CaseSensitive))
            {
                Draft.Text = CurrentText;
            }
            // An unchanged range is left out, so a restored answer follows the conversation's current range.
            const bool bStoredRange = EditSnapshot.IsSet() && Input.Key == EditSnapshot->AnnotationId
                && FIntPoint(StartFrame, FinishFrame) == JJAnimReviewNotes::Range(EditSnapshot.GetValue());
            if (&Input == &NoteDraft && StartFrame != INDEX_NONE && !bStoredRange)
            {
                Draft.StartFrame = StartFrame;
                Draft.EndFrame = FMath::Max(StartFrame, FinishFrame);
            }

            const bool bSaved = PersistDraft(Input.Asset, Draft, bSwitching);
            Input.bNeedsSave = !bSaved;
            return bSaved;
        }

        void RetryPendingDrafts(const FString& NextAsset, const FString& FailedAsset)
        {
            for (auto AssetIt = PendingDrafts.CreateIterator(); AssetIt; ++AssetIt)
            {
                if (AssetIt.Key() == NextAsset || AssetIt.Key() == FailedAsset)
                {
                    continue;
                }
                auto& Records = AssetIt.Value();
                bool bSavedText = true;
                // Preserve the old key on disk until its replacement has been written.
                for (const bool bRemove : { false, true })
                {
                    if (bRemove && !bSavedText)
                    {
                        break;
                    }
                    for (auto DraftIt = Records.CreateIterator(); DraftIt; ++DraftIt)
                    {
                        if (DraftIt.Value().Text.IsEmpty() != bRemove)
                        {
                            continue;
                        }
                        FString Error;
                        if (JJAnimReviewService::SaveDraft(AssetIt.Key(), DraftIt.Value(), Error))
                        {
                            DraftIt.RemoveCurrent();
                        }
                        else
                        {
                            bSavedText = false;
                        }
                        ReportDraftIssue(Error);
                    }
                }
                if (Records.IsEmpty())
                {
                    AssetIt.RemoveCurrent();
                }
            }
        }

        bool FlushDrafts(bool bSwitching = false, const FString& NextAsset = FString())
        {
            CancelDraftTimer();
            const bool bNoteSaved = !Text || FlushDraftInput(NoteDraft, *Text, bSwitching);
            const bool bBriefSaved = !BriefInput || FlushDraftInput(BriefDraft, *BriefInput, bSwitching);
            RetryPendingDrafts(NextAsset, bNoteSaved && bBriefSaved ? FString() : Asset);
            return bNoteSaved && bBriefSaved;
        }

        void LoadDrafts()
        {
            if (Asset.IsEmpty())
            {
                Drafts.Reset();
                return;
            }
            FJJReviewDrafts Read;
            FString Error;
            if (JJAnimReviewService::ReadDrafts(Asset, Read, Error))
            {
                Drafts.Reset();
                for (const FJJReviewDraft& Draft : Read.Drafts)
                {
                    SetCachedDraft(Draft);
                }
            }
            if (const auto* Records = PendingDrafts.Find(Asset))
            {
                for (const auto& Record : *Records)
                {
                    SetCachedDraft(Record.Value);
                }
            }
            ReportDraftIssue(Error);
        }

        void RestoreNoteDraft(const FJJReviewDraft& Draft, bool bFromSelection)
        {
            NoteDraft.Key = Draft.Key;
            NoteDraft.bNeedsSave = ForgetPendingDraft(NoteDraft.Asset, Draft.Key);
            Text->SetText(FText::FromString(Draft.Text));
            if (!bFromSelection || Draft.StartFrame != INDEX_NONE)
            {
                StartFrame = Draft.StartFrame;
                FinishFrame = Draft.EndFrame;
            }
            bRangeFromSelection = bFromSelection;
        }

        bool RestoreNewDraft()
        {
            if (const FJJReviewDraft* Draft = Drafts.Find(FString()))
            {
                RestoreNoteDraft(*Draft, false);
                Status->SetText(FText::FromString(TEXT("지난번에 쓰던 글을 되살렸습니다. 본 선택과 붙이지 않은 이미지는 다시 넣어 주세요.")));
                return true;
            }
            return false;
        }

        // The conversation left the latest take, so its range is read from the newest take that still has it.
        void RestoreRetainedRange(const FString& Key)
        {
            for (int32 Index = Takes.Num() - 1; Index >= 0; --Index)
            {
                const FJJReviewAnnotation* Note = Takes[Index].Annotations.FindByPredicate([&Key](const FJJReviewAnnotation& Item)
                {
                    return Item.AnnotationId == Key;
                });
                if (Note)
                {
                    const FIntPoint Range = JJAnimReviewNotes::Range(*Note);
                    StartFrame = Range.X;
                    FinishFrame = Range.Y;
                    return;
                }
            }
        }

        void ContinueDraft(const FString& Key)
        {
            if (!FlushDrafts())
            {
                ShowDraftIssue();
                return;
            }
            if (const FJJReviewDraft* Draft = Drafts.Find(Key))
            {
                ResetInput();
                RestoreNoteDraft(*Draft, false);
                if (StartFrame == INDEX_NONE && !Key.IsEmpty())
                {
                    RestoreRetainedRange(Key);
                }
                ShowAttachments();
                SyncDrawing();
            }
            RebuildDraftRows();
            ShowDraftIssue();
        }

        void RebuildDraftRows()
        {
            DraftRows->ClearChildren();
            TArray<FString> Keys;
            Drafts.GetKeys(Keys);
            Keys.Sort();
            for (const FString& Key : Keys)
            {
                if (Key == TEXT("brief") || Key == NoteDraft.Key)
                {
                    continue;
                }
                if (!Key.IsEmpty() && (!bLoaded || Bundle.Annotations.ContainsByPredicate([&](const FJJReviewAnnotation& Note)
                {
                    return Note.AnnotationId == Key;
                })))
                {
                    continue;
                }
                const FString Preview = Drafts.FindChecked(Key).Text.Left(30).Replace(TEXT("\n"), TEXT(" "));
                DraftRows->AddSlot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1)
                    [
                        SNew(STextBlock).Text(FText::FromString(Preview))
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("이어 쓰기"))).OnClicked_Lambda([this, Key]()
                        {
                            ContinueDraft(Key);
                            return FReply::Handled();
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("버리기"))).OnClicked_Lambda([this, Key]()
                        {
                            FJJReviewDraft Removal;
                            Removal.Key = Key;
                            if (PersistDraft(Asset, Removal, false))
                            {
                                RebuildDraftRows();
                            }
                            ShowDraftIssue();
                            return FReply::Handled();
                        })
                    ]
                ];
            }
        }

        void ClearSavedDraft(FDraftInput& Input)
        {
            FJJReviewDraft Removal;
            Removal.Key = Input.Key;
            PersistDraft(Input.Asset, Removal, true);
            Input.bNeedsSave = false;
            if (!NoteDraft.bNeedsSave && !BriefDraft.bNeedsSave)
            {
                CancelDraftTimer();
            }
        }

        void RestoreStoredRange()
        {
            const auto* Note = Bundle.Annotations.FindByPredicate([this](const FJJReviewAnnotation& Item)
            {
                return Item.AnnotationId == NoteDraft.Key;
            });
            const FIntPoint Range = Note ? JJAnimReviewNotes::Range(*Note) : FIntPoint(INDEX_NONE, INDEX_NONE);
            StartFrame = Range.X;
            FinishFrame = Range.Y;
            bRangeFromSelection = Note != nullptr;
        }

        TSharedRef<SWidget> BuildDraftNotice(bool bBrief)
        {
            return SNew(SHorizontalBox)
                .Visibility_Lambda([this, bBrief]()
                {
                    const FDraftInput& Input = bBrief ? BriefDraft : NoteDraft;
                    const auto& Widget = bBrief ? BriefInput : Text;
                    return Widget && IsDraftDirty(Input, *Widget) ? EVisibility::Visible : EVisibility::Collapsed;
                })
                + SHorizontalBox::Slot().FillWidth(1)
                [
                    SNew(STextBlock).AutoWrapText(true)
                    .Text(FText::FromString(TEXT("아직 저장하지 않은 글입니다(임시 보관 중). 저장해야 AI가 볼 수 있습니다.")))
                ]
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SButton).Text(FText::FromString(TEXT("쓰던 글 버리기"))).OnClicked_Lambda([this, bBrief]()
                    {
                        FDraftInput& Input = bBrief ? BriefDraft : NoteDraft;
                        const auto& Widget = bBrief ? BriefInput : Text;
                        FJJReviewDraft Removal;
                        Removal.Key = Input.Key;
                        if (PersistDraft(Input.Asset, Removal, false))
                        {
                            Widget->SetText(FText::FromString(Input.BaseText));
                            Input.bNeedsSave = false;
                            if (!NoteDraft.bNeedsSave && !BriefDraft.bNeedsSave)
                            {
                                CancelDraftTimer();
                            }
                            if (bBrief)
                            {
                                RefreshBrief();
                            }
                            else
                            {
                                RestoreStoredRange();
                                if (!Selected.AnnotationId.IsEmpty())
                                {
                                    EditSnapshot.Reset();
                                    LoadSelectedInput(Selected);
                                    ShowAttachments();
                                    ShowSelectionStatus();
                                }
                            }
                            RebuildDraftRows();
                        }
                        ShowDraftIssue();
                        return FReply::Handled();
                    })
                ];
        }

        TSharedRef<SWidget> BuildBrief()
        {
            return SNew(SExpandableArea).InitiallyCollapsed(false)
                .HeaderContent()
                [
                    SNew(STextBlock).Text(FText::FromString(TEXT("클립 전체 방향")))
                ]
                .BodyContent()
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SAssignNew(BriefInput, SJJAnimReviewNoteInput).HintText(FText::FromString(TEXT("클립 전체에 적용할 방향 (최대 800자)")))
                        .Status([this](const FString& Message)
                        {
                            Status->SetText(FText::FromString(Message));
                        })
                        .Changed([this]()
                        {
                            DraftChanged(BriefDraft);
                        })
                    ]
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        BuildDraftNotice(true)
                    ]
                    + SVerticalBox::Slot().AutoHeight().MaxHeight(100)
                    [
                        SAssignNew(BriefAttachments, SScrollBox)
                    ]
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("방향 저장"))).OnClicked_Lambda([this]()
                        {
                            SaveBrief(FString());
                            return FReply::Handled();
                        })
                    ]
                ];
        }

        void ShowBriefConflict()
        {
            Status->SetText(FText::FromString(TEXT("파일의 클립 방향이 바뀌었습니다. 저장하면 지금 쓰는 글로 덮어씁니다.")));
        }

        void RefreshBrief(bool bRestoreDraft = false)
        {
            bBriefConflict = false;
            if (bRestoreDraft)
            {
                BriefDraft = FDraftInput{Asset, TEXT("brief"), FString()};
                BriefExpected = FJJReviewBrief();
                BriefInput->SetText(FText::GetEmpty());
                BriefInput->ClearImages();
            }
            const bool bDirty = IsDraftDirty(BriefDraft, *BriefInput);
            FJJReviewBrief Read;
            FString Error;
            bBriefLoaded = !Asset.IsEmpty() && JJAnimReviewService::ReadBrief(Asset, Read, Error);
            if (bBriefLoaded)
            {
                BriefExpected = MoveTemp(Read);
                const FString StoredText = BriefExpected.Text.Replace(TEXT("\r\n"), TEXT("\n"));
                bBriefConflict = bDirty && !StoredText.Equals(BriefDraft.BaseText, ESearchCase::CaseSensitive);
                if (!bDirty)
                {
                    BriefDraft.BaseText = StoredText;
                    BriefInput->SetText(FText::FromString(StoredText));
                }
            }
            else if (!Error.IsEmpty())
            {
                Status->SetText(FText::FromString(Error));
            }
            if (bRestoreDraft)
            {
                if (const FJJReviewDraft* Draft = Drafts.Find(BriefDraft.Key))
                {
                    bBriefConflict = bBriefLoaded && !BriefDraft.BaseText.Equals(Draft->BaseText, ESearchCase::CaseSensitive);
                    if (!bBriefLoaded)
                    {
                        BriefDraft.BaseText = Draft->BaseText;
                    }
                    BriefDraft.bNeedsSave = ForgetPendingDraft(Asset, BriefDraft.Key);
                    BriefInput->SetText(FText::FromString(Draft->Text));
                }
            }
            ShowBriefAttachments();
        }

        void OpenImage(const FString& Image)
        {
            FString Root;
            FString Error;
            FJJAnimReviewStore Store;
            if (FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error) && Store.OpenReadOnly(Root, Asset, Error))
            {
                const FString Path = Store.GetImagePath(Image);
                if (!Path.IsEmpty())
                {
                    FPlatformProcess::LaunchFileInDefaultExternalApplication(*Path);
                }
            }
        }

        void ShowBriefAttachments()
        {
            BriefAttachments->ClearChildren();
            if (!bBriefLoaded)
            {
                return;
            }
            for (const FString& Image : BriefExpected.Images)
            {
                BriefAttachments->AddSlot()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1)
                    [
                        SNew(SButton).Text(FText::FromString(Image)).OnClicked_Lambda([this, Image]()
                        {
                            OpenImage(Image);
                            return FReply::Handled();
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("첨부 해제"))).OnClicked_Lambda([this, Image]()
                        {
                            SaveBrief(Image);
                            return FReply::Handled();
                        })
                    ]
                ];
            }
        }

        void SaveBrief(const FString& RemoveImage)
        {
            const UAnimSequence* Anim = Animation();
            if (!bBriefLoaded || !Anim || Anim->GetPathName() != BriefDraft.Asset || BriefDraft.Asset != Asset)
            {
                Status->SetText(FText::FromString(TEXT("클립 방향을 새로고침하세요.")));
                return;
            }
            FJJReviewBrief Next = BriefExpected;
            const bool bRemove = !RemoveImage.IsEmpty();
            const TArray<FJJReviewNewImage> NoImages;
            if (bRemove)
            {
                Next.Images.Remove(RemoveImage);
            }
            else
            {
                Next.Text = BriefInput->GetText().ToString();
            }
            FString Error;
            if (!JJAnimReviewService::SaveBrief(BriefDraft.Asset, BriefExpected, Next,
                bRemove ? NoImages : BriefInput->GetImages(), Error))
            {
                Status->SetText(FText::FromString(Error));
                return;
            }
            if (!bRemove)
            {
                ClearSavedDraft(BriefDraft);
                BriefDraft.BaseText = Next.Text;
                BriefInput->ClearImages();
                BriefExpected.Text = Next.Text;
            }
            RefreshBrief();
            if (bBriefLoaded)
            {
                Status->SetText(FText::FromString(Error.IsEmpty() ? TEXT("클립 방향을 저장했습니다.") : Error));
            }
            if (bBriefConflict)
            {
                ShowBriefConflict();
            }
            ShowDraftIssue();
        }

        void ResetInput()
        {
            NoteDraft = FDraftInput{Asset, FString(), FString()};
            Text->SetText(FText::GetEmpty());
            Text->ClearImages();
            EditSnapshot.Reset();
            bNoteConflict = false;
            StartFrame = INDEX_NONE;
            FinishFrame = INDEX_NONE;
            bRangeFromSelection = false;
            Selected = FJJReviewAnnotation();
            PendingSelectionId.Reset();
            LastAnsweredQuestion.Reset();
        }

        // My own saved change is not a conflict for the text I am still writing.
        void AdoptOwnEdit(const FString& AnnotationId)
        {
            const bool bDirty = IsDraftDirty(NoteDraft, *Text) || !Text->GetImages().IsEmpty();
            FJJReviewBundle Latest;
            TArray<FJJReviewBundle> Retained;
            FString Error;
            if (!bDirty || !EditSnapshot.IsSet() || !JJAnimReviewService::ReadLatest(Asset, Latest, Retained, Error))
            {
                return;
            }

            const FJJReviewAnnotation* Saved = Latest.Annotations.FindByPredicate([&AnnotationId](const FJJReviewAnnotation& Note)
            {
                return Note.AnnotationId == AnnotationId;
            });
            if (Saved)
            {
                RebaseInput(*Saved);
            }
        }

        void ShowAttachments()
        {
            Attachments->ClearChildren();
            const FJJReviewReply Editable = JJAnimReviewEditing::EditableMessage(Selected);
            for (const FString& Image : Editable.Images)
            {
                Attachments->AddSlot()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1)
                    [
                        SNew(SButton).Text(FText::FromString(Image)).OnClicked_Lambda([this, Image]()
                        {
                            OpenImage(Image);
                            return FReply::Handled();
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("첨부 해제"))).OnClicked_Lambda([this, Image]()
                        {
                            auto Note = Selected;
                            if (!FlushDrafts())
                            {
                                ShowDraftIssue();
                                return FReply::Handled();
                            }
                            const auto Target = JJAnimReviewEditing::EditTarget(Selected);
                            const FJJReviewReply Message = JJAnimReviewEditing::EditableMessage(Selected);
                            Note.Text = Message.Text;
                            Note.Frame = Target == EJJReviewEditTarget::First ? Message.Frame : INDEX_NONE;
                            Note.EndFrame = Target == EJJReviewEditTarget::First ? Message.EndFrame : INDEX_NONE;
                            Note.Images = Message.Images;
                            Note.Images.Remove(Image);
                            const FString Operation = Target == EJJReviewEditTarget::First ? TEXT("update") : TEXT("reply");
                            FString Error;
                            if (JJAnimReviewService::EditAnnotationWithImages(Asset, Bundle.ContentId, Note, Operation,
                                {}, Error, nullptr, &Selected))
                            {
                                AdoptOwnEdit(Note.AnnotationId);
                                Refresh();
                            }
                            else
                            {
                                Status->SetText(FText::FromString(Error));
                                ShowDraftIssue();
                            }
                            return FReply::Handled();
                        })
                    ]
                ];
            }
        }

        void ShowWeight()
        {
            bDrawingInputsDirty = true;
        }

        void UpdatePaint(const TMap<FName, FJJReviewBoneColor>& Colors)
        {
            const auto Scene = GetScene();
            auto* Mesh = Scene ? Scene->GetPreviewMeshComponent() : nullptr;
            bool bSame = !bPaintDirty && Colors.Num() == PaintColors.Num();
            for (const auto& Pair : Colors)
            {
                const auto* Old = PaintColors.Find(Pair.Key);
                if (!Old || Old->Color != Pair.Value.Color)
                {
                    bSame = false;
                    break;
                }
            }
            const bool bPersonaView = Mesh && (Mesh->bDrawMorphTargetVerts
                || (Mesh->bDrawBoneInfluences && !bFallbackWeight));
            FString Reason;
            bool bUnsafeMaterial = bPaintApplied
                && !JJAnimReviewEngineCompat::VisualizationMaterialReady(PaintMaterial.Get(), Mesh, Reason);
            if (bForcedPaintLOD && Mesh)
            {
                const auto* PreviewAsset = Mesh->GetSkeletalMeshAsset();
                const auto* Data = PreviewAsset ? PreviewAsset->GetResourceForRendering() : nullptr;
                if (!Data || Mesh->GetForcedLOD() != ForcedPaintLOD + 1 || Mesh->ComputeMinLOD() > ForcedPaintLOD
                    || Data->CurrentFirstLODIdx > ForcedPaintLOD || Data->PendingFirstLODIdx > ForcedPaintLOD)
                {
                    bUnsafeMaterial = true;
                    Reason = TEXT("LOD 설정이 바뀌어 칠한 LOD를 보장할 수 없어 본 가중치·색 선으로 대체합니다.");
                }
            }
            if (bSame && !bUnsafeMaterial && bPersonaView == bPaintBlockedPersona)
            {
                return;
            }
            RestoreWeight();
            PaintColors = Colors;
            bPaintDirty = false;
            bPaintBlockedPersona = bPersonaView;
            if (!Mesh || Colors.IsEmpty())
            {
                if (bPaintSelection || bGroups)
                {
                    Status->SetText(FText::FromString(TEXT("칠할 대상이 없습니다. 본·그룹을 선택하거나 현재 프레임의 주석 표시 구간을 확인하세요.")));
                }
                return;
            }
            if (bPersonaView)
            {
                Status->SetText(FText::FromString(TEXT("Persona의 본 가중치·모프 타깃 보기가 켜져 있어 칠하지 않습니다.")));
                return;
            }
            TMap<int32, TArray<FLinearColor>> LODColors;
            UMaterial* Material = nullptr;
            if (!bUnsafeMaterial)
            {
                Material = JJAnimReviewEngineCompat::VertexColorMaterial(Mesh, Reason);
            }
            bool bNoTargets = false;
            bool bCanPaint = Material && JJAnimReviewEngineCompat::BuildVertexColors(
                Mesh->GetSkeletalMeshAsset(), Colors, LODColors, Reason, &bNoTargets);
            if (bNoTargets)
            {
                Status->SetText(FText::FromString(Reason));
                return;
            }
            // A24: a forced LOD is still clamped by minimum LOD and streaming residency.
            const auto* SkeletalAsset = Mesh->GetSkeletalMeshAsset();
            const auto* RenderData = SkeletalAsset ? SkeletalAsset->GetResourceForRendering() : nullptr;
            const IConsoleVariable* GlobalForcedLOD = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkeletalMeshForceLOD"));
            if (bCanPaint && RenderData && LODColors.Num() < RenderData->LODRenderData.Num()
                && GlobalForcedLOD && GlobalForcedLOD->GetInt() >= 0)
            {
                bCanPaint = false;
                Reason += TEXT("전역 LOD 강제가 켜져 있어 본 가중치·색 선으로 대체합니다.");
            }
            const bool bPartialLOD = bCanPaint && RenderData && LODColors.Num() < RenderData->LODRenderData.Num();
            if (bPartialLOD)
            {
                const int32 MinimumLOD = FMath::Max3(Mesh->ComputeMinLOD(),
                    static_cast<int32>(RenderData->CurrentFirstLODIdx), static_cast<int32>(RenderData->PendingFirstLODIdx));
                int32 PaintLOD = MAX_int32;
                for (const auto& Pair : LODColors)
                {
                    if (Pair.Key >= MinimumLOD)
                    {
                        PaintLOD = FMath::Min(PaintLOD, Pair.Key);
                    }
                }
                if (PaintLOD != MAX_int32)
                {
                    ILODSyncInterface& LODSync = *Mesh;
                    SavedRenderedLOD = LODSync.GetForceRenderedLOD();
                    SavedStreamedLOD = LODSync.GetForceStreamedLOD();
                    Mesh->SetForcedLOD(PaintLOD + 1);
                    if (Mesh->GetForcedLOD() == PaintLOD + 1)
                    {
                        bForcedPaintLOD = true;
                        ForcedPaintLOD = PaintLOD;
                        Reason += FString::Printf(TEXT("칠하기 중 LOD %d로 고정합니다. 해제 시 원래 LOD 설정을 복원합니다."), PaintLOD);
                    }
                    else
                    {
                        LODSync.SetForceRenderedLOD(SavedRenderedLOD);
                        LODSync.SetForceStreamedLOD(SavedStreamedLOD);
                        bCanPaint = false;
                        Reason += TEXT("외부 LOD 강제로 칠한 LOD를 보장할 수 없어 본 가중치·색 선으로 대체합니다.");
                    }
                }
                else
                {
                    bCanPaint = false;
                    Reason += TEXT("현재 표시 가능한 LOD에 칠할 데이터가 없어 본 가중치·색 선으로 대체합니다.");
                }
            }
            if (!bCanPaint)
            {
                FString WeightReason;
                if (!JJAnimReviewEngineCompat::BoneWeightMaterialReady(Mesh, WeightReason))
                {
                    Status->SetText(FText::FromString(Reason + TEXT(" 본 가중치 머티리얼도 조건 불충족: 색 선만 표시합니다. ") + WeightReason));
                    return;
                }
            }
            WeightMesh = Mesh;
            WeightAsset = Mesh->GetSkinnedAsset();
            SavedMaterialCount = Mesh->GetNumMaterials();
            for (int32 Slot = 0; Slot < SavedMaterialCount; ++Slot)
            {
                // A25: Slate members are invisible to GC; keep original materials strongly referenced.
                SavedMaterials.Emplace(Mesh->GetMaterial(Slot));
            }
            if (bCanPaint)
            {
                PaintMaterial.Reset(Material);
                for (const auto& Pair : LODColors)
                {
                    // A24: exact render-vertex count checked in BuildVertexColors, no engine resize fallback.
                    Mesh->SetVertexColorOverride_LinearColor(Pair.Key, Pair.Value);
                    PaintedLODs.Add(Pair.Key);
                }
                for (int32 Slot = 0; Slot < SavedMaterialCount; ++Slot)
                {
                    Mesh->SetMaterial(Slot, Material);
                }
                bPaintApplied = true;
                if (!JJAnimReviewEngineCompat::VisualizationMaterialReady(Material, Mesh, Reason))
                {
                    RestoreWeight();
                    Status->SetText(FText::FromString(Reason));
                    return;
                }
            }
            else
            {
                Mesh->BonesOfInterest.Reset();
                for (const auto& Pair : Colors)
                {
                    const int32 Index = Mesh->GetBoneIndex(Pair.Key);
                    if (Index != INDEX_NONE)
                    {
                        Mesh->BonesOfInterest.Add(Index);
                    }
                }
                Mesh->SetShowBoneWeight(true);
                bFallbackWeight = true;
                if (Reason.IsEmpty())
                {
                    Reason = TEXT("정점 색을 적용할 수 없어 본 가중치·색 선으로 대체합니다.");
                }
            }
            if (!Reason.IsEmpty())
            {
                Status->SetText(FText::FromString(Reason));
            }
            Mesh->MarkRenderStateDirty();
            Scene->InvalidateViews();
        }

        void RestoreWeight()
        {
            if (auto* Mesh = WeightMesh.Get())
            {
                if (bForcedPaintLOD)
                {
                    ILODSyncInterface& LODSync = *Mesh;
                    LODSync.SetForceRenderedLOD(SavedRenderedLOD);
                    LODSync.SetForceStreamedLOD(SavedStreamedLOD);
                }
                for (int32 LOD : PaintedLODs)
                {
                    Mesh->ClearVertexColorOverride(LOD);
                }
                if (Mesh->GetSkinnedAsset() == WeightAsset.Get() && Mesh->GetNumMaterials() == SavedMaterialCount)
                {
                    if (bFallbackWeight && Mesh->bDrawBoneInfluences)
                    {
                        Mesh->SetShowBoneWeight(false);
                    }
                    if (Mesh->bDrawBoneInfluences || Mesh->bDrawMorphTargetVerts)
                    {
                        // Persona enabled its own view while ours was active. Fix its restore buffer
                        // without disabling that view or leaving our vertex material in it.
                        Mesh->SkelMaterials.Reset();
                        for (const auto& Material : SavedMaterials)
                        {
                            Mesh->SkelMaterials.Add(Material.Get());
                        }
                    }
                    else
                    {
                        for (int32 Slot = 0; Slot < SavedMaterials.Num(); ++Slot)
                        {
                            Mesh->SetMaterial(Slot, SavedMaterials[Slot].Get());
                        }
                    }
                    Mesh->MarkRenderStateDirty();
                }
                else if (bFallbackWeight && Mesh->bDrawBoneInfluences)
                {
                    // Persona replaced the asset before broadcasting: never restore old materials.
                    Mesh->SkelMaterials = Mesh->GetMaterials();
                    Mesh->SetShowBoneWeight(false);
                    Mesh->MarkRenderStateDirty();
                }
                if (bFallbackWeight)
                {
                    Mesh->BonesOfInterest.Reset();
                    const auto Scene = GetScene();
                    if (Scene && Scene->GetPreviewMeshComponent() == Mesh)
                    {
                        const int32 Bone = Scene->GetSelectedBoneIndex();
                        if (Bone != INDEX_NONE)
                        {
                            Mesh->BonesOfInterest.Add(Bone);
                        }
                    }
                }
            }
            WeightMesh.Reset();
            WeightAsset.Reset();
            SavedMaterials.Reset();
            PaintMaterial.Reset();
            PaintedLODs.Reset();
            PaintColors.Reset();
            bForcedPaintLOD = false;
            bPaintApplied = false;
            bFallbackWeight = false;
        }

        TSharedPtr<IPersonaPreviewScene> GetScene() const
        {
            const auto Pinned = Editor.Pin();
            if (!Pinned)
            {
                return nullptr;
            }
            return Pinned->GetPersonaToolkit()->GetPreviewScene();
        }

        UAnimSequence* Animation() const
        {
            const auto Scene = GetScene();
            return Scene ? Cast<UAnimSequence>(Scene->GetPreviewAnimationAsset()) : nullptr;
        }

        TSharedRef<SWidget> BuildQuestions()
        {
            return SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                    [
                        SNew(STextBlock)
                        .Text(FText::FromString(TEXT("모든 클립의 확인 요청 (없음)")))
                        .Visibility_Lambda([this]()
                        {
                            return Questions.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
                        })
                    ]
                    + SHorizontalBox::Slot().FillWidth(1)
                    [
                        SNew(SButton)
                        .HAlign(HAlign_Left)
                        .Visibility_Lambda([this]()
                        {
                            return Questions.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
                        })
                        .OnClicked_Lambda([this]()
                        {
                            bQuestionsExpanded = !bQuestionsExpanded;
                            if (bQuestionsExpanded)
                            {
                                ScanQuestions();
                            }
                            else
                            {
                                RebuildQuestions();
                            }
                            return FReply::Handled();
                        })
                        [
                            SAssignNew(QuestionHeader, STextBlock)
                        ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("다음")))
                        .Visibility_Lambda([this]()
                        {
                            return Questions.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
                        })
                        .OnClicked_Lambda([this]()
                        {
                            const FJJReviewQuestion* Last = LastAnsweredQuestion.IsSet() ? &LastAnsweredQuestion.GetValue() : nullptr;
                            const int32 Index = JJAnimReviewService::NextQuestion(Questions, Asset, Selected.AnnotationId, Last);
                            if (Index != INDEX_NONE)
                            {
                                GoToQuestion(Questions[Index]);
                            }
                            return FReply::Handled();
                        })
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("새로고침")))
                        .OnClicked_Lambda([this]()
                        {
                            ScanQuestions();
                            return FReply::Handled();
                        })
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SBox).HeightOverride(160)
                    .Visibility_Lambda([this]()
                    {
                        return bQuestionsExpanded && !Questions.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
                    })
                    [
                        SAssignNew(QuestionRows, SScrollBox)
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SAssignNew(QuestionReadIssues, STextBlock)
                ];
        }

        void ScanQuestions()
        {
            FString Error;
            if (!JJAnimReviewService::ReadQuestions(Questions, UnreadableQuestions, Error))
            {
                Status->SetText(FText::FromString(Error));
            }
            RebuildQuestions();
        }

        void ReplaceCurrentQuestions()
        {
            Questions.RemoveAll([this](const FJJReviewQuestion& Question)
            {
                return Question.Asset.Equals(Bundle.Asset, ESearchCase::IgnoreCase);
            });
            if (JJAnimReviewEngineCompat::AnimationPackageExists(Bundle.Asset))
            {
                JJAnimReviewService::AppendQuestions(Bundle, Questions);
            }
            JJAnimReviewService::SortQuestions(Questions);
            RebuildQuestions();
        }

        void RebuildQuestions()
        {
            QuestionRows->ClearChildren();
            if (Questions.IsEmpty())
            {
                bQuestionsExpanded = false;
            }

            TSet<FString> Clips;
            for (const FJJReviewQuestion& Question : Questions)
            {
                Clips.Add(Question.Asset);
            }
            QuestionHeader->SetText(FText::FromString(FString::Printf(
                TEXT("%s 모든 클립의 확인 요청 (%d개 · 클립 %d개)"),
                bQuestionsExpanded ? TEXT("▾") : TEXT("▸"), Questions.Num(), Clips.Num())));

            QuestionReadIssues->SetVisibility(UnreadableQuestions > 0 ? EVisibility::Visible : EVisibility::Collapsed);
            if (UnreadableQuestions > 0)
            {
                QuestionReadIssues->SetText(FText::FromString(FString::Printf(
                    TEXT("읽지 못한 기록 %d개"), UnreadableQuestions)));
            }
            if (!bQuestionsExpanded)
            {
                return;
            }

            for (const FJJReviewQuestion& Question : Questions)
            {
                const FJJReviewAnnotation& Item = Question.Annotation;
                const FString Range = JJAnimReviewNotes::RangeText(Item);
                const FString Clip = FPackageName::ObjectPathToObjectName(Question.Asset);
                FString Label = FString::Printf(TEXT("%s · %s"), *Clip, *Range);
                const int32 InstructionIndex = Item.Replies.FindLastByPredicate([](const FJJReviewReply& Reply)
                {
                    return Reply.Author.IsEmpty();
                });
                if (InstructionIndex != INDEX_NONE || Item.Author.IsEmpty())
                {
                    const FJJReviewReply Message = InstructionIndex != INDEX_NONE
                        ? Item.Replies[InstructionIndex] : JJAnimReviewNotes::FirstMessage(Item);
                    const FString Preview = Message.Text.IsEmpty() ? TEXT("이미지 참고") : Message.Text;
                    Label += TEXT("\n지시: ") + Preview.Replace(TEXT("\r\n"), TEXT(" ")).Replace(TEXT("\n"), TEXT(" ")).Left(80);
                }
                Label += TEXT("\n") + JJAnimReviewNotes::LastMessage(Item).Text;
                QuestionRows->AddSlot()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1)
                    [
                        SNew(SButton)
                        .ButtonColorAndOpacity_Lambda([this, Question]()
                        {
                            return Question.Asset.Equals(Asset, ESearchCase::IgnoreCase)
                                && Question.Annotation.AnnotationId == Selected.AnnotationId
                                ? FLinearColor(0.25f, 0.5f, 0.8f) : FLinearColor::White;
                        })
                        .OnClicked_Lambda([this, Question]()
                        {
                            GoToQuestion(Question);
                            return FReply::Handled();
                        })
                        [
                            SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(Label))
                        ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top)
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("괜찮음")))
                        .OnClicked_Lambda([this, Question]()
                        {
                            ResolveQuestion(Question);
                            return FReply::Handled();
                        })
                    ]
                ];
            }
        }

        void QuestionUnavailable(const FString& Reason)
        {
            ScanQuestions();
            Status->SetText(FText::FromString(Reason));
        }

        void GoToQuestion(FJJReviewQuestion Question)
        {
            if (!FlushDrafts())
            {
                ShowDraftIssue();
                return;
            }
            if (Question.Asset.Equals(Asset, ESearchCase::IgnoreCase))
            {
                ReceiveQuestion(MoveTemp(Question));
                return;
            }

            FString Error;
            UAnimSequence* Target = JJAnimReviewEngineCompat::LoadAnimation(Question.Asset, Error);
            if (!Target)
            {
                QuestionUnavailable(TEXT("클립을 열 수 없습니다. ") + Error);
                return;
            }

            const auto Current = Editor.Pin();
            const USkeleton* Skeleton = Current ? Current->GetPersonaToolkit()->GetSkeleton() : nullptr;
            // A67: mirror PersonaToolkit's compatibility check before switching.
            if (Skeleton && Target->GetSkeleton() && Skeleton->IsCompatibleForEditor(Target->GetSkeleton()))
            {
                Current->SetAnimationAsset(Target);
                if (Animation() == Target)
                {
                    if (!Asset.Equals(Question.Asset, ESearchCase::IgnoreCase))
                    {
                        Refresh();
                    }
                    ReceiveQuestion(MoveTemp(Question));
                    return;
                }
            }

            if (!OpenAnnotations(FindOrOpenAnimationEditor(Target), &Question))
            {
                QuestionUnavailable(TEXT("클립의 리뷰 주석 탭을 열 수 없습니다. ") + Question.Asset);
            }
        }

        void ReceiveQuestion(FJJReviewQuestion Question)
        {
            if (bRefreshing)
            {
                PendingQuestion = MoveTemp(Question);
                return;
            }

            const UAnimSequence* Current = Animation();
            if (!Current || !Current->GetPathName().Equals(Question.Asset, ESearchCase::IgnoreCase))
            {
                QuestionUnavailable(TEXT("요청의 클립이 이 창에 열리지 않았습니다. ") + Question.Asset);
                return;
            }

            // Validate against the saved review even if the tab already shows this clip.
            FJJReviewBundle Latest;
            TArray<FJJReviewBundle> Retained;
            FString Error;
            if (!JJAnimReviewService::ReadLatest(Question.Asset, Latest, Retained, Error))
            {
                QuestionUnavailable(Error);
                return;
            }
            const auto FindPending = [&Question](const FJJReviewAnnotation& Item)
            {
                return Item.AnnotationId == Question.Annotation.AnnotationId && JJAnimReviewNotes::Turn(Item) == EJJReviewTurn::User;
            };
            const FJJReviewAnnotation* Item = Latest.Annotations.FindByPredicate(FindPending);
            if (!Item)
            {
                QuestionUnavailable(TEXT("답변·해결 또는 새 테이크로 이 요청은 더 이상 대기 중이 아닙니다."));
                return;
            }

            const FJJReviewAnnotation* Displayed = Bundle.Annotations.FindByPredicate(FindPending);
            if (!bLoaded || !Asset.Equals(Question.Asset, ESearchCase::IgnoreCase)
                || Bundle.Take != Latest.Take || Bundle.ContentId != Latest.ContentId
                || !Displayed || !JJAnimReviewEditing::SameEditTarget(*Displayed, *Item))
            {
                Refresh();
                Item = Bundle.Annotations.FindByPredicate(FindPending);
                if (!bLoaded || !Asset.Equals(Question.Asset, ESearchCase::IgnoreCase) || !Item)
                {
                    QuestionUnavailable(TEXT("클립의 최신 리뷰에서 대기 중인 요청을 읽지 못했습니다."));
                    return;
                }
            }
            Select(*Item);
        }

        void SelectPendingQuestion()
        {
            if (PendingQuestion.IsSet())
            {
                FJJReviewQuestion Question = MoveTemp(PendingQuestion.GetValue());
                PendingQuestion.Reset();
                ReceiveQuestion(MoveTemp(Question));
            }
        }

        void ResolveQuestion(FJJReviewQuestion Question)
        {
            if (Question.Asset.Equals(Asset, ESearchCase::IgnoreCase))
            {
                Write(TEXT("resolve"), false, &Question.Annotation);
                return;
            }

            // Another animation editor may have answered this request since the last scan.
            FJJReviewBundle Latest;
            TArray<FJJReviewBundle> Retained;
            FString Error;
            if (!JJAnimReviewService::ReadLatest(Question.Asset, Latest, Retained, Error))
            {
                QuestionUnavailable(Error);
                return;
            }
            if (!Latest.Annotations.ContainsByPredicate([&Question](const FJJReviewAnnotation& Item)
                {
                    return Item.AnnotationId == Question.Annotation.AnnotationId && JJAnimReviewNotes::Turn(Item) == EJJReviewTurn::User;
                }))
            {
                QuestionUnavailable(TEXT("답변·해결 또는 새 테이크로 이 요청은 더 이상 대기 중이 아닙니다."));
                return;
            }
            if (!JJAnimReviewService::EditAnnotationWithImages(Question.Asset, Question.ContentId, Question.Annotation,
                TEXT("resolve"), {}, Error, nullptr, &Question.Annotation))
            {
                Status->SetText(FText::FromString(Error));
                return;
            }
            Questions.RemoveAll([&Question](const FJJReviewQuestion& Candidate)
            {
                return Candidate.Asset.Equals(Question.Asset, ESearchCase::IgnoreCase)
                    && Candidate.Annotation.AnnotationId == Question.Annotation.AnnotationId;
            });
            RebuildQuestions();
        }

        FString ConversationLabel(const FJJReviewAnnotation& Item, const FString& Heading) const
        {
            FString Label = Drafts.Contains(Item.AnnotationId) ? TEXT("[쓰던 글] ") + Heading : Heading;
            const auto AddMessage = [&](const FJJReviewReply& Message)
            {
                Label += Message.Author == TEXT("ai") ? TEXT("\nAI") : TEXT("\n나");
                if (!Message.Take.IsEmpty() && Item.AnnotationId == Selected.AnnotationId)
                {
                    Label += TEXT("(") + Message.Take + TEXT(")");
                }
                const FString Text = Message.Text.IsEmpty() && !Message.Images.IsEmpty() ? TEXT("이미지 참고") : Message.Text;
                Label += TEXT(": ") + Text;
                if (Item.AnnotationId == Selected.AnnotationId)
                {
                    for (const FString& Image : Message.Images)
                    {
                        Label += TEXT("\n  ") + Image;
                    }
                }
            };

            if (Item.AnnotationId == Selected.AnnotationId)
            {
                AddMessage(JJAnimReviewNotes::FirstMessage(Item));
                Label += JJAnimReviewNotes::PoseText(Item, Bundle.ProfileSettings.ForwardYawOffset);
                for (const FJJReviewReply& Message : Item.Replies)
                {
                    AddMessage(Message);
                }
            }
            else
            {
                AddMessage(JJAnimReviewNotes::LastMessage(Item));
                if (Item.Replies.IsEmpty() && Item.Text.IsEmpty())
                {
                    Label += JJAnimReviewNotes::PoseText(Item, Bundle.ProfileSettings.ForwardYawOffset);
                }
            }
            return Label;
        }

        TSharedRef<SWidget> BuildConversationRow(const FJJReviewAnnotation& Item, EJJReviewTurn Turn)
        {
            const TCHAR* State = TEXT("끝남");
            const TCHAR* StateButton = TEXT("다시 열기");
            if (Turn == EJJReviewTurn::User)
            {
                State = TEXT("확인해 주세요");
                StateButton = TEXT("괜찮음");
            }
            else if (Turn == EJJReviewTurn::AI)
            {
                State = TEXT("AI가 고칠 차례");
                StateButton = TEXT("해결");
            }

            FString Heading = JJAnimReviewNotes::Number(Item, Bundle.Annotations) + TEXT(" · ")
                + JJAnimReviewNotes::AnnotationLine(Item, 0) + TEXT(" · ") + State;
            const int32 Count = JJAnimReviewNotes::InstructionCount(Item);
            if (Count > 1)
            {
                Heading += FString::Printf(TEXT(" · 지시 %d번째"), Count);
            }
            if (Item.AuthoredTake != Bundle.Take)
            {
                Heading += TEXT(" ") + JJAnimReviewNotes::AuthoredTakeLabel(Item, Bundle.Take, LastFrames);
            }

            return SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(3)
                [
                    SNew(SColorBlock).Color(JJAnimReviewNotes::GroupColor(Item.GroupName)).Size(FVector2D(12, 12))
                ]
                + SHorizontalBox::Slot().FillWidth(1)
                [
                    SNew(SButton)
                    .ButtonColorAndOpacity_Lambda([this, Item]()
                    {
                        return Item.AnnotationId == Selected.AnnotationId
                            ? FLinearColor(0.25f, 0.5f, 0.8f) : FLinearColor::White;
                    }).OnClicked_Lambda([this, Item]()
                    {
                        Select(Item);
                        return FReply::Handled();
                    })
                    [
                        SNew(STextBlock).AutoWrapText(true).Text_Lambda([this, Item, Heading]()
                        {
                            return FText::FromString(ConversationLabel(Item, Heading));
                        })
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SButton).Text(FText::FromString(StateButton))
                    .OnClicked_Lambda([this, Item, Turn]()
                    {
                        Write(Turn == EJJReviewTurn::Done ? TEXT("reopen") : TEXT("resolve"), false, &Item);
                        return FReply::Handled();
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(SButton).Text(FText::FromString(TEXT("삭제"))).OnClicked_Lambda([this, Item]()
                    {
                        Write(TEXT("delete"), false, &Item);
                        return FReply::Handled();
                    })
                ];
        }

        void Refresh()
        {
            const FString WeightGroup = bPaintSelection && ChosenGroup.IsValid() ? *ChosenGroup : FString();
            const FString PreviousAsset = Asset;
            UAnimSequence* Anim = Animation();
            const FString NextAsset = Anim ? Anim->GetPathName() : FString();
            const bool bChangedAsset = NextAsset != PreviousAsset;
            if (bChangedAsset)
            {
                FlushDrafts(true, NextAsset);
                Asset = NextAsset;
                Drafts.Reset();
                ResetInput();
                LoadDrafts();
            }
            const FString SelectedId = Selected.AnnotationId.IsEmpty() ? PendingSelectionId : Selected.AnnotationId;
            bRefreshing = true;
            RestoreWeight();
            StopDrawing();
            Rows->ClearChildren();
            PendingNoteCount = 0;
            Attachments->ClearChildren();
            Selected = FJJReviewAnnotation();
            LoadGroups();
            FString Error;
            if (!Anim || !JJAnimReviewService::ReadLatest(Anim->GetPathName(), Bundle, Takes, Error))
            {
                bLoaded = false;
                PendingSelectionId = SelectedId;
                ResetGhostTakes();
                Status->SetText(FText::FromString(Error.IsEmpty() ? TEXT("Open an AnimSequence.") : Error));
                bRefreshing = false;
                LoadGhost();
                FinishDraftRefresh(bChangedAsset);
                SelectPendingQuestion();
                return;
            }
            bLoaded = true;
            PendingSelectionId.Reset();
            const auto* Restored = Bundle.Annotations.FindByPredicate([&](const FJJReviewAnnotation& Note)
            {
                return Note.AnnotationId == SelectedId;
            });
            if (Restored)
            {
                Selected = *Restored;
                LoadSelectedInput(*Restored);
            }
            ShowAttachments();
            LastFrames.Reset();
            FString Root;
            FJJAnimReviewStore Store;
            FString FrameError;
            if (FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, FrameError) && Store.OpenReadOnly(Root, Asset, FrameError))
            {
                Store.ReadAnnotationFrames(Bundle, LastFrames);
            }
            Status->SetText(FText::FromString(Bundle.Take));

            // Ghost candidates: every retained take except the latest, newest first.
            ResetGhostTakes();
            for (int32 Index = Takes.Num() - 2; Index >= 0; --Index)
            {
                if (Takes[Index].ContentId.StartsWith(TEXT("pose_md5_v2:")))
                {
                    GhostTakes.Add(MakeShared<FString>(Takes[Index].Take));
                }
            }
            GhostTake->RefreshOptions();
            if (!GhostTakes.IsEmpty())
            {
                SelectedGhostTake = GhostTakes[0];
                GhostTake->SetSelectedItem(SelectedGhostTake);
            }

            for (EJJReviewTurn Turn : { EJJReviewTurn::User, EJJReviewTurn::AI })
            {
                for (const FJJReviewAnnotation& Item : Bundle.Annotations)
                {
                    if (JJAnimReviewNotes::Turn(Item) == Turn)
                    {
                        PendingNoteCount += Turn == EJJReviewTurn::User ? 1 : 0;
                        Rows->AddSlot()
                        [
                            BuildConversationRow(Item, Turn)
                        ];
                    }
                }
            }

            const TSharedRef<SVerticalBox> Done = SNew(SVerticalBox);
            int32 DoneCount = 0;
            for (const FJJReviewAnnotation& Item : Bundle.Annotations)
            {
                if (JJAnimReviewNotes::Turn(Item) == EJJReviewTurn::Done)
                {
                    ++DoneCount;
                    Done->AddSlot().AutoHeight()
                    [
                        BuildConversationRow(Item, EJJReviewTurn::Done)
                    ];
                }
            }
            if (DoneCount > 0)
            {
                Rows->AddSlot()
                [
                    SNew(SExpandableArea).InitiallyCollapsed(true)
                    .HeaderContent()
                    [
                        SNew(STextBlock).Text(FText::FromString(FString::Printf(TEXT("끝난 대화 %d개"), DoneCount)))
                    ]
                    .BodyContent()
                    [
                        Done
                    ]
                ];
            }
            bRefreshing = false;
            LoadGhost();
            if (!WeightGroup.IsEmpty() && Asset == PreviousAsset)
            {
                for (const auto& Choice : GroupChoices)
                {
                    if (*Choice == WeightGroup)
                    {
                        GroupChoice->SetSelectedItem(Choice);
                        ShowWeight();
                        break;
                    }
                }
            }
            ShowWeight();
            ShowSelectionStatus();
            FinishDraftRefresh(bChangedAsset);
            ReplaceCurrentQuestions();
            SelectPendingQuestion();
        }

        void FinishDraftRefresh(bool bChangedAsset)
        {
            RefreshBrief(bChangedAsset);
            const FString ReadError = bLoaded ? FString() : Status->GetText().ToString();
            const bool bRestoredNew = bChangedAsset && RestoreNewDraft();
            if (bRestoredNew && !ReadError.IsEmpty())
            {
                Status->SetText(FText::FromString(ReadError + TEXT("\n") + Status->GetText().ToString()));
            }
            if (bBriefConflict)
            {
                const FString Before = Status->GetText().ToString();
                ShowBriefConflict();
                if (bRestoredNew)
                {
                    Status->SetText(FText::FromString(Before + TEXT("\n") + Status->GetText().ToString()));
                }
            }
            RebuildDraftRows();
            ShowDraftIssue();
        }

        void ShowSelectionStatus()
        {
            if (bNoteConflict)
            {
                Status->SetText(FText::FromString(JJAnimReviewEditing::EditTarget(Selected) == EJJReviewEditTarget::Append
                    ? TEXT("그 사이 원래 주석이 바뀌었습니다. 저장하면 지금 쓰는 글을 새 답변으로 더합니다.")
                    : TEXT("그 사이 원래 주석이 바뀌었습니다. 저장하면 내 마지막 말이 지금 쓰는 글로 바뀝니다.")));
            }
            else if (!Selected.AnnotationId.IsEmpty() && JJAnimReviewNotes::Turn(Selected) == EJJReviewTurn::User)
            {
                Status->SetText(FText::FromString(TEXT("괜찮으면 '괜찮음'을, 고칠 점이 있으면 답변을 적어 저장하세요.")));
            }
        }

        // Keeps the unsaved text and any range the user chose, but edits the conversation as it is now.
        void RebaseInput(const FJJReviewAnnotation& Item)
        {
            if (FIntPoint(StartFrame, FinishFrame) == JJAnimReviewNotes::Range(EditSnapshot.GetValue()))
            {
                const FIntPoint Range = JJAnimReviewNotes::Range(Item);
                StartFrame = Range.X;
                FinishFrame = Range.Y;
            }
            EditSnapshot = Item;
            NoteDraft.BaseText = JJAnimReviewEditing::EditableMessage(Item).Text.Replace(TEXT("\r\n"), TEXT("\n"));
            DraftChanged(NoteDraft);
        }

        void LoadSelectedInput(const FJJReviewAnnotation& Item)
        {
            const bool bSameKey = Item.AnnotationId == NoteDraft.Key;
            const FJJReviewReply Editable = JJAnimReviewEditing::EditableMessage(Item);
            const FString Message = Editable.Text.Replace(TEXT("\r\n"), TEXT("\n"));
            const bool bDirty = IsDraftDirty(NoteDraft, *Text) || !Text->GetImages().IsEmpty();
            if (bSameKey && bDirty && EditSnapshot.IsSet())
            {
                if (!JJAnimReviewEditing::SameEditTarget(EditSnapshot.GetValue(), Item))
                {
                    bNoteConflict = true;
                    RebaseInput(Item);
                }
                return;
            }

            const FIntPoint Range = JJAnimReviewNotes::Range(Item);
            StartFrame = Range.X;
            FinishFrame = Range.Y;
            bRangeFromSelection = true;
            bNoteConflict = false;
            EditSnapshot = Item;
            NoteDraft = FDraftInput{Asset, Item.AnnotationId, Message};
            if (const FJJReviewDraft* Draft = Drafts.Find(Item.AnnotationId); Draft && !bSameKey)
            {
                bNoteConflict = !Message.Equals(Draft->BaseText, ESearchCase::CaseSensitive);
                RestoreNoteDraft(*Draft, true);
            }
            else
            {
                Text->SetText(FText::FromString(Message));
            }
            Text->ClearImages();
        }

        void Select(const FJJReviewAnnotation& Item)
        {
            if (Item.AnnotationId != NoteDraft.Key && !FlushDrafts())
            {
                ShowDraftIssue();
                return;
            }
            if (LastAnsweredQuestion.IsSet() && LastAnsweredQuestion->Annotation.AnnotationId != Item.AnnotationId)
            {
                LastAnsweredQuestion.Reset();
            }
            Selected = Item;
            LoadSelectedInput(Item);
            PendingSelectionId.Reset();
            ShowAttachments();
            RebuildDraftRows();

            const auto Scene = GetScene();
            UAnimSequence* Anim = Animation();
            UDebugSkelMeshComponent* Mesh = Scene ? Scene->GetPreviewMeshComponent() : nullptr;
            const FIntPoint Range = JJAnimReviewNotes::Range(Item);
            if (Anim && Mesh && Mesh->GetSingleNodeInstance() && Range.X >= 0)
            {
                // A13: Scrub without notifies, keys or asset writes.
                Mesh->GetSingleNodeInstance()->SetPlaying(false);
                Mesh->GetSingleNodeInstance()->SetPosition(Range.X * Anim->GetSamplingFrameRate().AsInterval(), false);
                Scene->InvalidateViews();
            }
            SyncDrawing();
            if (Anim && Range.Y > FMath::RoundToInt(Anim->GetPlayLength() * Anim->GetSamplingFrameRate().AsDecimal()))
            {
                Status->SetText(FText::FromString(TEXT("지금 클립보다 뒤의 구간입니다. 시작·끝을 다시 정하고 저장하세요.")));
            }
            ShowSelectionStatus();
            ShowDraftIssue();
        }

        void Write(const FString& Operation, bool bPose, const FJJReviewAnnotation* Row = nullptr)
        {
            const bool bWriteContent = Operation == TEXT("add") || Operation == TEXT("update");
            const bool bReply = Operation == TEXT("reply");
            if ((bWriteContent || bReply) && NoteDraft.Asset != Asset)
            {
                Status->SetText(FText::FromString(TEXT("입력칸의 주석은 다른 클립에 속합니다. 클립을 새로고침하세요.")));
                return;
            }
            if ((Operation == TEXT("update") || bReply)
                && (Selected.AnnotationId.IsEmpty() || NoteDraft.Key != Selected.AnnotationId))
            {
                Status->SetText(FText::FromString(TEXT("입력칸의 주석과 선택한 주석이 다릅니다. 저장할 주석을 먼저 선택하세요.")));
                return;
            }
            if ((Operation == TEXT("update") || bReply) && !EditSnapshot.IsSet())
            {
                Status->SetText(FText::FromString(TEXT("주석을 다시 선택한 뒤 저장하세요.")));
                return;
            }

            UAnimSequence* Anim = Animation();
            const auto Scene = GetScene();
            UDebugSkelMeshComponent* Mesh = Scene ? Scene->GetPreviewMeshComponent() : nullptr;
            if (!bLoaded || !Anim || Anim->GetPathName() != Asset || !Mesh || !Mesh->GetSingleNodeInstance())
            {
                Status->SetText(FText::FromString(TEXT("Create a review bundle and refresh this tab.")));
                return;
            }
            FJJReviewAnnotation Item = Row ? *Row : Selected;
            const bool bPoseRange = bPose && StartFrame != INDEX_NONE;
            FString Error;
            if (bReply)
            {
                const FJJReviewReply Editable = JJAnimReviewEditing::EditableMessage(Selected);
                const FIntPoint Range = JJAnimReviewNotes::Range(Selected);
                const bool bChangedRange = StartFrame >= 0 && (StartFrame != Range.X || FinishFrame != Range.Y);
                Item.Text = Text->GetText().ToString();
                Item.Images = Editable.Images;
                Item.Replies.Reset();
                Item.Frame = bChangedRange ? StartFrame : INDEX_NONE;
                Item.EndFrame = bChangedRange ? FinishFrame : INDEX_NONE;
            }
            if (bWriteContent)
            {
                if (Operation == TEXT("add"))
                {
                    Item = FJJReviewAnnotation();
                }
                Item.Text = Text->GetText().ToString();
                const bool bUseRange = !bPose && StartFrame != INDEX_NONE && (Operation == TEXT("update") || !bRangeFromSelection);
                Item.Frame = bUseRange ? StartFrame : CurrentFrame();
                Item.EndFrame = bUseRange ? FinishFrame : Item.Frame;
                if (Operation == TEXT("add"))
                {
                    if (const auto* Group = FindGroup())
                    {
                        Item.GroupName = Group->Name;
                        Item.Bones = Group->Bones;
                    }
                    else
                    {
                        Item.Bones = ExpandedSelection();
                        if (Item.Bones.Num() == 1)
                        {
                            Item.Bone = Item.Bones[0];
                        }
                    }
                }
                if (bPose)
                {
                    // A14/A30: manual controller names gate both structured and text instructions.
                    const TSet<FName> ModifiedBones = JJAnimReviewEngineCompat::ModifiedPreviewBones(Mesh);
                    if (ModifiedBones.IsEmpty())
                    {
                        Status->SetText(FText::FromString(TEXT("No preview changes above 0.1cm / 0.5deg.")));
                        return;
                    }
                    const double Time = Mesh->GetSingleNodeInstance()->GetCurrentTime();
                    FJJReviewPoseData Original;
                    if (!JJAnimReviewEngineCompat::Sample(Anim, TArray<double>{Time}, Original, Error))
                    {
                        Status->SetText(FText::FromString(Error));
                        return;
                    }
                    const int32 Root = Original.ParentIndices.IndexOfByKey(INDEX_NONE);
                    if (Original.BoneNames.IsValidIndex(Root) && ModifiedBones.Contains(Original.BoneNames[Root])
                        && !JJAnimReviewEngineCompat::NormalizeInstructionRoot(Anim, Mesh, Original, Error))
                    {
                        Status->SetText(FText::FromString(Error));
                        return;
                    }
                    FJJReviewPoseSample Preview;
                    Preview.SourceFrame = Item.Frame;
                    for (FName Bone : Original.BoneNames)
                    {
                        const int32 Index = Mesh->GetBoneIndex(Bone);
                        if (!Mesh->GetComponentSpaceTransforms().IsValidIndex(Index))
                        {
                            Status->SetText(FText::FromString(TEXT("Preview mesh is missing a sampled bone.")));
                            return;
                        }
                        Preview.ComponentTransforms.Add(FJJReviewTransform::FromTransform(Mesh->GetComponentSpaceTransforms()[Index]));
                    }
                    Item.PoseInstructions = JJAnimReviewEditing::PoseInstructions(
                        Original, Preview, 0.1, 0.5, &ModifiedBones);
                    Item.PoseResults = JJAnimReviewEditing::PoseResults(Original, Preview);
                    if (Item.PoseInstructions.IsEmpty())
                    {
                        Status->SetText(FText::FromString(TEXT("No preview changes above 0.1cm / 0.5deg.")));
                        return;
                    }
                }
            }
            const FJJReviewAnnotation* Expected = nullptr;
            if (Operation == TEXT("update") || bReply)
            {
                Expected = &EditSnapshot.GetValue();
            }
            else if (Operation == TEXT("resolve") && Row)
            {
                Expected = Row;
            }
            const bool bSaved = JJAnimReviewService::EditAnnotationWithImages(Asset, Bundle.ContentId, Item, Operation,
                bWriteContent || bReply ? Text->GetImages() : TArray<FJJReviewNewImage>(), Error, nullptr, Expected);
            if (!bSaved)
            {
                Status->SetText(FText::FromString(Error));
                return;
            }
            if (bWriteContent)
            {
                ClearSavedDraft(NoteDraft);
                ResetInput();
                RestoreNewDraft();
            }
            else if (bReply)
            {
                if (JJAnimReviewNotes::Turn(Selected) == EJJReviewTurn::User)
                {
                    FJJReviewQuestion& Position = LastAnsweredQuestion.Emplace();
                    Position.Asset = Asset;
                    Position.Annotation = Selected;
                }
                ClearSavedDraft(NoteDraft);
                NoteDraft.BaseText = Item.Text;
                Text->SetText(FText::FromString(NoteDraft.BaseText));
                EditSnapshot.Reset();
                Text->ClearImages();
            }
            else if (Operation == TEXT("delete"))
            {
                if (NoteDraft.Asset == Asset && NoteDraft.Key == Item.AnnotationId)
                {
                    ClearSavedDraft(NoteDraft);
                    ResetInput();
                    RestoreNewDraft();
                }
                else
                {
                    FJJReviewDraft Removal;
                    Removal.Key = Item.AnnotationId;
                    PersistDraft(Asset, Removal, true);
                }
            }
            Refresh();
            if (bPose)
            {
                const FString Message = bPoseRange ? TEXT("포즈 지시는 현재 프레임에 기록됨. ") : TEXT("포즈 지시 저장됨. ");
                Status->SetText(FText::FromString(Message + TEXT("미리보기 수정은 유지됩니다. 아래 '본 수정 초기화'로 지울 수 있습니다.")));
            }
        }

        void StopDrawing()
        {
            ReleaseGhost();
            if (const auto Scene = DrawingScene.Pin())
            {
                Scene->UnregisterOnPostTick(this);
                if (Lines.IsValid())
                {
                    Scene->RemoveComponent(Lines.Get());
                }
                Scene->InvalidateViews();
            }
            Lines.Reset();
            DrawingScene.Reset();
            DrawingMesh.Reset();
        }

        void ReleaseGhost()
        {
            // A28: unregister/destroy before releasing GC references, including on pending/failed requests.
            if (GhostMesh.IsValid())
            {
                GhostMesh->SetVisibility(false);
                if (const auto Scene = DrawingScene.Pin())
                {
                    Scene->RemoveComponent(GhostMesh.Get());
                }
                GhostMesh->DestroyComponent();
            }
            GhostMesh.Reset();
            GhostMID.Reset();
            GhostBoneSamples.Reset();
            GhostParents.Reset();
            GhostComponentPose.Reset();
            bGhostMeshFailed = false;
            GhostMessage.Reset();
        }

        void UpdateGhostStatus()
        {
            if (GhostMessage == LastGhostMessage)
            {
                return;
            }
            LastGhostMessage = GhostMessage;
            if (!GhostMessage.IsEmpty())
            {
                Status->SetText(FText::FromString(GhostMessage));
            }
        }

        FTransform SpacedGhostBasis(UDebugSkelMeshComponent* Mesh) const
        {
            // A33: same front as sheet yaw zero, including an explicit review profile.
            const double ForwardYaw = Bundle.bEstimatedProfile
                ? FJJReviewCaptureSettings().ForwardYawOffset : Bundle.ProfileSettings.ForwardYawOffset;
            return JJAnimReviewNotes::OffsetGhostBasis(
                JJAnimReviewEngineCompat::PreviewGhostBasis(Mesh), ForwardYaw, GhostSpacingCm);
        }

        bool UpdateGhost(UDebugSkelMeshComponent* Mesh, double Time)
        {
            check(IsInGameThread());
            if (bGhostMeshFailed)
            {
                UpdateGhostStatus();
                return false;
            }
            if (!GhostMesh.IsValid())
            {
                bool bPending = false;
                UMaterial* Material = JJAnimReviewEngineCompat::GhostMaterial(bPending, GhostMessage);
                if (!Material)
                {
                    bGhostMeshFailed = !bPending;
                    UpdateGhostStatus();
                    // Pending means draw nothing, never the opaque fallback or line ghost.
                    return bPending;
                }
                const auto Scene = DrawingScene.Pin();
                USkeletalMesh* PreviewAsset = Mesh->GetSkeletalMeshAsset();
                if (!Scene || !Scene->GetActor() || !PreviewAsset)
                {
                    GhostMessage = TEXT("선 고스트 사용: 미리보기 액터 또는 메시 없음.");
                    bGhostMeshFailed = true;
                    UpdateGhostStatus();
                    return false;
                }
                if (!JJAnimReviewEngineCompat::PoseMapping(PreviewAsset, GhostPose.BoneNames, GhostBoneSamples, GhostParents))
                {
                    GhostMessage = TEXT("선 고스트 사용: 이전 take에 현재 메시의 본이 없습니다.");
                    bGhostMeshFailed = true;
                    UpdateGhostStatus();
                    return false;
                }
                GhostComponentPose.SetNum(GhostBoneSamples.Num());
                GhostMesh.Reset(NewObject<UPoseableMeshComponent>(Scene->GetActor(), NAME_None, RF_Transient));
                GhostMID.Reset(UMaterialInstanceDynamic::Create(Material, GhostMesh.Get()));
                if (!GhostMesh.IsValid() || !GhostMID.IsValid())
                {
                    ReleaseGhost();
                    GhostMessage = TEXT("선 고스트 사용: 고스트 컴포넌트 또는 MID 생성 실패.");
                    bGhostMeshFailed = true;
                    UpdateGhostStatus();
                    return false;
                }
                GhostMID->SetFlags(RF_Transient);
                GhostMID->SetVectorParameterValue(TEXT("GhostColor"), FLinearColor(1.0f, 0.05f, 0.65f));
                GhostMID->SetScalarParameterValue(TEXT("GhostOpacity"), 0.22f);
                GhostMesh->SetVisibility(false);
                GhostMesh->PrimaryComponentTick.bCanEverTick = false;
                GhostMesh->SetComponentTickEnabled(false);
                GhostMesh->SetCastShadow(false);
                GhostMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                GhostMesh->SetGenerateOverlapEvents(false);
                GhostMesh->bSelectable = false;
                GhostMesh->SetSkinnedAssetAndUpdate(PreviewAsset);
                for (int32 Slot = 0; Slot < GhostMesh->GetNumMaterials(); ++Slot)
                {
                    GhostMesh->SetMaterial(Slot, GhostMID.Get());
                }
                Scene->AddComponent(GhostMesh.Get(), Mesh->GetComponentTransform());
                GhostMessage = TEXT("이전 테이크 메시 고스트 표시 중 (Loop 누적·루프 경계에서는 위치 오차가 있을 수 있습니다).");
            }

            // A28: public local-pose array avoids repeated parent-chain reconstruction in setters.
            if (GhostMesh->BoneSpaceTransforms.Num() != GhostBoneSamples.Num() || !GhostMesh->IsRegistered())
            {
                ReleaseGhost();
                GhostMessage = TEXT("선 고스트 사용: 고스트 등록 또는 본 변환 배열 불일치.");
                bGhostMeshFailed = true;
                UpdateGhostStatus();
                return false;
            }
            GhostMesh->SetWorldTransform(SpacedGhostBasis(Mesh));
            FTransform RawRoot;
            FTransform LockedRoot;
            const bool bLockRoot = JJAnimReviewEngineCompat::GhostRootLock(Mesh, GhostPose, Time, RawRoot, LockedRoot);
            for (int32 Bone = 0; Bone < GhostBoneSamples.Num(); ++Bone)
            {
                const FTransform PoseTransform = JJAnimReviewComparison::AtTime(GhostPose, GhostBoneSamples[Bone], Time);
                GhostComponentPose[Bone] = bLockRoot
                    ? JJAnimReviewNotes::RebaseRoot(PoseTransform, RawRoot, LockedRoot) : PoseTransform;
            }
            if (!JJAnimReviewEngineCompat::ApplyLocalPose(GhostMesh.Get(), GhostParents, GhostComponentPose))
            {
                ReleaseGhost();
                GhostMessage = TEXT("선 고스트 사용: 고스트 등록 또는 본 변환 배열 불일치.");
                bGhostMeshFailed = true;
                UpdateGhostStatus();
                return false;
            }
            GhostMesh->SetVisibility(true);
            UpdateGhostStatus();
            return true;
        }

        void ResetGhostTakes()
        {
            LastGhostMessage.Reset();
            SelectedGhostTake.Reset();
            GhostTakes.Reset();
            GhostPose = FJJReviewPoseData();
            bGhostLoaded = false;
            if (GhostTake.IsValid())
            {
                GhostTake->ClearSelection();
                GhostTake->RefreshOptions();
            }
        }

        void LoadGhost()
        {
            if (bRefreshing)
            {
                return;
            }
            GhostPose = FJJReviewPoseData();
            bGhostLoaded = false;
            const TSharedPtr<FString> Choice = SelectedGhostTake;
            if (bGhost && bLoaded && Choice.IsValid() && GhostTakes.Contains(Choice))
            {
                FString Error;
                if (JJAnimReviewService::ReadTakePose(Asset, *Choice, GhostPose, Error))
                {
                    bGhostLoaded = true;
                    Status->SetText(FText::FromString(TEXT("이전 테이크 포즈를 읽었습니다.")));
                }
                else
                {
                    Status->SetText(FText::FromString(Error));
                }
            }
            else if (bGhost && bLoaded && GhostTakes.IsEmpty())
            {
                Status->SetText(FText::FromString(TEXT("No earlier take to compare. Change the animation and create another review bundle.")));
            }

            SyncDrawing();
        }

        void SyncDrawing()
        {
            bDrawingInputsDirty = true;
            StopDrawing();
            const bool bAnyNotes = bLoaded && bNotes && Bundle.Annotations.ContainsByPredicate([this](const auto& Item)
            {
                return Item.Status == TEXT("open") || Item.AnnotationId == Selected.AnnotationId;
            });
            const bool bGroupTargets = bLoaded && bGroups && Groups.ContainsByPredicate([](const auto& Group)
            {
                return !Group.Bones.IsEmpty();
            });
            const bool bAny = bAnyNotes || (bLoaded && bGhost && bGhostLoaded) || bGroupTargets || bPaintSelection;
            const auto Scene = GetScene();
            if (!bAny || !Scene || !Scene->GetActor())
            {
                RestoreWeight();
                PaintColors.Reset();
                if (!bAny && (bPaintSelection || bGroups))
                {
                    Status->SetText(FText::FromString(TEXT("칠할 대상이 없습니다. 본·그룹 또는 표시할 주석을 확인하세요.")));
                }
                return;
            }
            auto* PreviewMesh = Scene->GetPreviewMeshComponent();
            TArray<int32> Parents;
            DrawBoneNames.Reset();
            if (PreviewMesh)
            {
                for (int32 Index = 0; Index < PreviewMesh->GetNumBones(); ++Index)
                {
                    const FName Name = PreviewMesh->GetBoneName(Index);
                    DrawBoneNames.Add(Name);
                    Parents.Add(PreviewMesh->GetBoneIndex(PreviewMesh->GetParentBone(Name)));
                }
            }
            TSet<FName> SkinBones;
            const bool bAvailable = JJAnimReviewEngineCompat::WeightedBones(
                PreviewMesh ? PreviewMesh->GetSkeletalMeshAsset() : nullptr, SkinBones);
            DrawSegments = JJAnimReviewNotes::WeightedSegments(DrawBoneNames, Parents, bAvailable ? &SkinBones : nullptr);
            GhostSegments = JJAnimReviewNotes::WeightedSegments(GhostPose.BoneNames, GhostPose.ParentIndices,
                bAvailable ? &SkinBones : nullptr);
            DrawJointMarkers = JJAnimReviewNotes::JointMarkers(DrawBoneNames);
            GhostJointMarkers = JJAnimReviewNotes::JointMarkers(GhostPose.BoneNames);
            // A15: LineBatch scene proxies require an actor owner in UE5.8.
            Lines.Reset(NewObject<ULineBatchComponent>(Scene->GetActor()));
            Lines->SetComponentTickEnabled(false);
            Scene->AddComponent(Lines.Get(), FTransform::Identity);
            DrawingScene = Scene;
            DrawingMesh = PreviewMesh ? PreviewMesh->GetSkeletalMeshAsset() : nullptr;
            Scene->RegisterOnPostTick(FSimpleDelegate::CreateSP(this, &SAnnotations::Draw));
            Draw();
        }

        void Draw()
        {
            const auto Scene = DrawingScene.Pin();
            UDebugSkelMeshComponent* Mesh = Scene ? Scene->GetPreviewMeshComponent() : nullptr;
            UAnimSequence* Anim = Animation();
            if (!Lines.IsValid())
            {
                return;
            }
            Lines->Flush();
            if (!Mesh || !Anim || Anim->GetPathName() != Asset || !Mesh->GetSingleNodeInstance()
                || Mesh->GetSkeletalMeshAsset() != DrawingMesh.Get())
            {
                RestoreWeight();
                StopDrawing();
                return;
            }
            const int32 Frame = FMath::RoundToInt(Mesh->GetSingleNodeInstance()->GetCurrentTime() * Anim->GetSamplingFrameRate().AsDecimal());
            // Cached membership is valid between adjacent enter/leave boundaries, including reverse scrubs.
            const bool bVisibleChanged = Frame < VisibleFromFrame || Frame >= VisibleUntilFrame;
            if (bDrawingInputsDirty || bVisibleChanged)
            {
                VisibleNotes.Reset();
                VisibleFromFrame = MIN_int64;
                VisibleUntilFrame = MAX_int64;
                if (bNotes && bLoaded)
                {
                    VisibleNotes = JJAnimReviewNotes::VisibleNotes(Bundle.Annotations, Frame, Selected.AnnotationId);
                    const auto Bounds = JJAnimReviewNotes::VisibilityBounds(Bundle.Annotations, Frame, Selected.AnnotationId);
                    VisibleFromFrame = Bounds.FromFrame;
                    VisibleUntilFrame = Bounds.UntilFrame;
                }
                if (bDrawingInputsDirty)
                {
                    DrawSelection = ExpandedSelection();
                }
                const auto* Group = FindGroup();
                DrawColors = JJAnimReviewNotes::BoneColors(Groups, Bundle.Annotations, VisibleNotes,
                    bGroups, bPaintSelection, Group ? Group->Bones : DrawSelection, Group ? Group->Name : FString());
                if (DrawColors.IsEmpty() && (bPaintSelection || bGroups))
                {
                    Status->SetText(FText::FromString(TEXT("칠할 대상이 없습니다. 본·그룹을 선택하거나 현재 프레임의 주석 표시 구간을 확인하세요.")));
                }
                bDrawingInputsDirty = false;
            }
            UpdatePaint(DrawColors);
            if (!bPaintApplied)
            {
                // D16 fallback shares the exact same bone colors/priority; only rendering changes.
                for (const auto& Segment : DrawSegments)
                {
                    const auto* BoneColor = DrawColors.Find(DrawBoneNames[Segment.Bone]);
                    if (!BoneColor)
                    {
                        continue;
                    }
                    const FVector Position = Mesh->GetBoneTransform(Segment.Bone).GetLocation();
                    Lines->DrawLine(Mesh->GetBoneTransform(Segment.Parent).GetLocation(), Position, BoneColor->Color, 0, 2, -1);
                    if (DrawJointMarkers[Segment.Bone])
                    {
                        Lines->DrawPoint(Position, FLinearColor(1.0f, 0.55f, 0.05f), 5, 0, -1);
                    }
                }
            }

            if (bGhost && bGhostLoaded && !UpdateGhost(Mesh, Mesh->GetSingleNodeInstance()->GetCurrentTime()))
            {
                // A28/D16: filtered wire ghost only after material/component failure.
                // A31: mesh and wire share both the basis and any stationary root-lock rebase.
                const double Time = Mesh->GetSingleNodeInstance()->GetCurrentTime();
                const FTransform ToWorld = SpacedGhostBasis(Mesh);
                FTransform RawRoot;
                FTransform LockedRoot;
                const bool bLockRoot = JJAnimReviewEngineCompat::GhostRootLock(Mesh, GhostPose, Time, RawRoot, LockedRoot);
                const FLinearColor GhostColor(1.0f, 0.0f, 1.0f);
                for (const auto& Segment : GhostSegments)
                {
                    const int32 Bone = Segment.Bone;
                    const int32 Parent = Segment.Parent;

                    FTransform Child = JJAnimReviewComparison::AtTime(GhostPose, Bone, Time);
                    FTransform ParentPose = JJAnimReviewComparison::AtTime(GhostPose, Parent, Time);
                    if (bLockRoot)
                    {
                        Child = JJAnimReviewNotes::RebaseRoot(Child, RawRoot, LockedRoot);
                        ParentPose = JJAnimReviewNotes::RebaseRoot(ParentPose, RawRoot, LockedRoot);
                    }
                    const FVector ChildLocation = ToWorld.TransformPosition(Child.GetLocation());
                    const FVector ParentLocation = ToWorld.TransformPosition(ParentPose.GetLocation());
                    Lines->DrawLine(ParentLocation, ChildLocation, GhostColor, 0, 1, -1);
                    if (GhostJointMarkers[Bone])
                    {
                        Lines->DrawPoint(ChildLocation, FLinearColor(1.0f, 0.55f, 0.05f), 5, 0, -1);
                    }
                }
            }

            for (const auto& Entry : VisibleNotes)
            {
                if (!bNotes)
                {
                    continue;
                }
                const auto& Item = Bundle.Annotations[Entry.Index];
                FVector P = FVector::ZeroVector;
                int32 TargetCount = 0;
                for (FName Bone : Entry.Bones)
                {
                    const int32 Index = Mesh->GetBoneIndex(Bone);
                    if (Index != INDEX_NONE)
                    {
                        P += Mesh->GetBoneTransform(Index).GetLocation();
                        ++TargetCount;
                    }
                }
                P = TargetCount > 0 ? P / TargetCount : Mesh->Bounds.Origin;
                FLinearColor Color = Item.AuthoredTake != Bundle.Take ? FLinearColor::Yellow : FLinearColor(0.0f, 1.0f, 1.0f);
                if (JJAnimReviewNotes::Turn(Item) == EJJReviewTurn::User)
                {
                    Color = FLinearColor(0.2f, 1.0f, 0.3f);
                }
                Lines->DrawPoint(P, Color, 12, 0, -1);
            }
        }

    private:
        TWeakPtr<IPersonaPreviewScene> BoundScene;
        FDelegateHandle SelectionHandle;
        TArray<FName> SelectedBones;
        TArray<FJJReviewBoneGroup> UserGroups;
        TArray<FJJReviewBoneGroup> Groups;
        TArray<TSharedPtr<FString>> GroupChoices;
        TSharedPtr<FString> ChosenGroup;
        TSharedPtr<STextComboBox> GroupChoice;
        TSharedPtr<SEditableTextBox> GroupName;
        TArray<TSharedPtr<FString>> Sides;
        TSharedPtr<STextComboBox> GroupSide;
        TSharedPtr<STextBlock> GroupStatus;
        TSharedPtr<SScrollBox> Attachments;
        bool bChildren = false;
        bool bPaintSelection = false;
        bool bGroups = false;
        bool bGroupsValid = false;
        int32 StartFrame = INDEX_NONE;
        int32 FinishFrame = INDEX_NONE;
        bool bRangeFromSelection = false;
        TWeakObjectPtr<UDebugSkelMeshComponent> WeightMesh;
        TWeakObjectPtr<USkinnedAsset> WeightAsset;
        int32 SavedMaterialCount = 0;
        int32 SavedRenderedLOD = INDEX_NONE;
        int32 SavedStreamedLOD = INDEX_NONE;
        int32 ForcedPaintLOD = INDEX_NONE;
        bool bForcedPaintLOD = false;
        TArray<TStrongObjectPtr<UMaterialInterface>> SavedMaterials;
        TStrongObjectPtr<UMaterial> PaintMaterial;
        TArray<int32> PaintedLODs;
        TMap<FName, FJJReviewBoneColor> PaintColors;
        TMap<FName, FJJReviewBoneColor> DrawColors;
        TArray<FJJReviewVisibleNote> VisibleNotes;
        int64 VisibleFromFrame = MIN_int64;
        int64 VisibleUntilFrame = MAX_int64;
        TArray<FName> DrawSelection;
        bool bDrawingInputsDirty = true;
        bool bPaintDirty = true;
        bool bPaintApplied = false;
        bool bFallbackWeight = false;
        bool bPaintBlockedPersona = false;
        TSharedPtr<SJJAnimReviewTargetPanel> TargetPanel;
        TWeakPtr<IAnimationEditor> Editor;
        TWeakPtr<IPersonaPreviewScene> DrawingScene;
        TStrongObjectPtr<ULineBatchComponent> Lines;
        TWeakObjectPtr<USkeletalMesh> DrawingMesh;
        TStrongObjectPtr<UPoseableMeshComponent> GhostMesh;
        TStrongObjectPtr<UMaterialInstanceDynamic> GhostMID;
        TArray<int32> GhostBoneSamples;
        TArray<int32> GhostParents;
        TArray<FTransform> GhostComponentPose;
        bool bGhostMeshFailed = false;
        FString GhostMessage;
        FString LastGhostMessage;
        TArray<FName> DrawBoneNames;
        TArray<bool> DrawJointMarkers;
        TArray<bool> GhostJointMarkers;
        TArray<FJJReviewBoneSegment> DrawSegments;
        TArray<FJJReviewBoneSegment> GhostSegments;
        TSharedPtr<SJJAnimReviewNoteInput> Text;
        TSharedPtr<SJJAnimReviewNoteInput> BriefInput;
        TSharedPtr<SVerticalBox> DraftRows;
        FDraftInput NoteDraft;
        FDraftInput BriefDraft;
        FTSTicker::FDelegateHandle DraftTimer;
        TMap<FString, FJJReviewDraft> Drafts;
        TMap<FString, TMap<FString, FJJReviewDraft>> PendingDrafts;
        FString DraftIssue;
        TSharedPtr<SScrollBox> BriefAttachments;
        FJJReviewBrief BriefExpected;
        bool bBriefLoaded = false;
        bool bBriefConflict = false;
        TOptional<FJJReviewAnnotation> EditSnapshot;
        bool bNoteConflict = false;
        TSharedPtr<STextBlock> Status;
        TSharedPtr<SScrollBox> Rows;
        TArray<FJJReviewQuestion> Questions;
        int32 UnreadableQuestions = 0;
        bool bQuestionsExpanded = false;
        TSharedPtr<STextBlock> QuestionHeader;
        TSharedPtr<SScrollBox> QuestionRows;
        TSharedPtr<STextBlock> QuestionReadIssues;
        TOptional<FJJReviewQuestion> LastAnsweredQuestion;
        TOptional<FJJReviewQuestion> PendingQuestion;
        int32 PendingNoteCount = 0;
        FJJReviewBundle Bundle;
        TArray<FJJReviewBundle> Takes;
        TMap<FString, int32> LastFrames;
        FJJReviewAnnotation Selected;
        FString PendingSelectionId;
        FString Asset;
        bool bLoaded = false;
        bool bNotes = true;
        TSharedPtr<STextComboBox> GhostTake;
        TSharedPtr<FString> SelectedGhostTake;
        bool bRefreshing = false;
        TArray<TSharedPtr<FString>> GhostTakes;
        FJJReviewPoseData GhostPose;
        double GhostSpacingCm = 0;
        bool bGhost = false;
        bool bGhostLoaded = false;
    };
}

bool JJAnimReviewAnnotationWidgetCompatPrivate::OpenAnnotations(TWeakPtr<IAnimationEditor> Weak,
    const FJJReviewQuestion* Question)
{
    const auto Editor = Weak.Pin();
    const auto Manager = Editor ? Editor->GetTabManager() : nullptr;
    if (!Manager)
    {
        return false;
    }
    // A12: Register a document-local dockable tab on explicit invocation.
    if (!Manager->HasTabSpawner(TabId))
    {
        Manager->RegisterTabSpawner(TabId, FOnSpawnTab::CreateLambda([Weak](const FSpawnTabArgs&)
        {
            TSharedRef<SAnnotations> Annotations = SNew(SAnnotations).Editor(Weak);
            TSharedRef<SDockTab> Tab = SNew(SDockTab).TabRole(ETabRole::PanelTab)
            [
                Annotations
            ];
            Tab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateLambda([WeakAnnotations = TWeakPtr<SAnnotations>(Annotations)](TSharedRef<SDockTab>)
            {
                if (const auto Widget = WeakAnnotations.Pin())
                {
                    Widget->Close();
                }
            }));
            Tabs.Add(Tab);
            return Tab;
        })).SetDisplayName(FText::FromString(TEXT("JJ 리뷰 주석")));
        Managers.Add(Manager);
    }
    const auto Tab = Manager->TryInvokeTab(TabId);
    if (!Tab)
    {
        return false;
    }
    if (Question)
    {
        if (!Tabs.ContainsByPredicate([&Tab](const TWeakPtr<SDockTab>& Known)
        {
            return Known.Pin() == Tab;
        }))
        {
            return false;
        }
        // A68: our spawner installs the widget after its first Refresh.
        StaticCastSharedRef<SAnnotations>(Tab->GetContent())->ReceiveQuestion(*Question);
    }
    return true;
}

void JJAnimReviewEngineCompat::OpenAnnotations(TWeakPtr<IAnimationEditor> Weak)
{
    JJAnimReviewAnnotationWidgetCompatPrivate::OpenAnnotations(Weak, nullptr);
}

void JJAnimReviewEngineCompat::CloseAnnotationTabs()
{
    using namespace JJAnimReviewAnnotationWidgetCompatPrivate;
    for (const auto& Weak : Tabs)
    {
        if (const auto Tab = Weak.Pin())
        {
            Tab->SetContent(SNullWidget::NullWidget);
            Tab->RequestCloseTab();
        }
    }
    Tabs.Reset();
    for (const auto& Weak : Managers)
    {
        if (const auto Manager = Weak.Pin())
        {
            Manager->UnregisterTabSpawner(TabId);
        }
    }
    Managers.Reset();
}
