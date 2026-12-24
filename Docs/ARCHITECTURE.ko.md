# JJAnimReviewKit 구현과 구조

UE 5.8 / Win64 Editor 전용 AnimSequence 및 AnimMontage 경계 리뷰 플러그인. 독립 repo용 기술 안내이며 2026-12-23 R12 소스를 기준으로 한다. [사용자 안내서](USER_GUIDE.ko.md), [AI 연동](../AI_USAGE.md), [엔진 호환 가정](../PORTING.md)을 참고한다.

R0~R18의 검사·시트·주석·그룹·포즈 지시·비교·원본 기준 리뷰·상호작용 대상·몽타주 경계·AI 확인 요청·튐 초과분·Markdown 지적 묶기·여러 클립 검사·관절 가동 범위·부위별 속도·굳은 팔·주석 임시 보관·모든 클립의 확인 요청 목록·무기 검사와 자동 표시를 구현했다. R6-fix2는 코드로 만든 임시 반투명 머티리얼과 PoseableMesh 고스트를 사용하고, 실패할 때 필터된 선 고스트로 대체한다.

## 모듈과 진입점

모듈은 `JJAnimReviewKitEditor` 하나다. Public 의존은 Core·CoreUObject·Engine, Private 의존은 AnimationBlueprintLibrary·Json·JsonUtilities·UnrealEd·AnimationEditor·Persona·Slate·SlateCore·RenderCore·RHI·Projects·DesktopPlatform·ImageCore·AnimGraph·AnimationEditMode·InputCore·PropertyEditor·EditorFramework·InteractiveToolsFramework이다. Ter 모듈에 의존하지 않는다.

```mermaid
flowchart TD
    Entry[Commandlet / Console / Blueprint·Python / Persona 툴바] --> Service[JJAnimReviewService::Run]
    Service --> Engine[EngineCompat: 에셋·프로필·CPU 포즈]
    Service --> Montage[MontageCompat / Montage: 경계 추출·포즈 비교]
    Service --> Model[Model / Checks / Findings / Comparison]
    Service --> Store[Store: 잠금·복구·저장·보존]
    Service --> Capture[CaptureCompat / Sheet]
    UI[주석 탭] --> Edit[ReadLatest / EditAnnotationWithImages / ReadBrief / SaveBrief / ReadTakePose]
    Edit --> Store
    Edit --> Engine
```

| 진입점 | 동작 |
|---|---|
| `UJJAnimReviewCommandlet::Main` | Asset·Profile·Output·Sheet·Sources·Loop·Skip 인자 해석, 서비스 종료 코드 전달 |
| `JJAnimReview.Create` / `JJAnimReview.Sheet` | 콘솔 인자를 요청으로 변환 |
| `UJJAnimReviewLibrary` | Blueprint/Python용 동기 wrapper와 out 결과 |
| Persona 툴바 | 현재 AnimSequence로 기본 출력·프로필 없는 capture 요청 |
| 주석 탭 | 최신 기본 출력 리뷰 읽기, 변경 검증, 주석 편집·고스트 표시 |

## 파일별 책임

다음 경로는 `Source/JJAnimReviewKitEditor/` 기준이다.

| 파일 | 책임 |
|---|---|
| `Public/JJAnimReviewTypes.h` | 리뷰·포즈·검사·주석의 reflected DTO |
| `Public/JJAnimReviewProfile.h` | Skeleton과 본·접지·소켓·검사 임계값 DataAsset |
| `Public/JJAnimReviewCaptureSettings.h` | 프레임·각도·셀·정면 방향 설정 |
| `Private/JJAnimReviewService.*` | 요청 검증과 분석·저장·캡처 순서 |
| `Private/JJAnimReviewModel.*` | 내용 해시·테이크 선택·직렬화·Markdown 요약 |
| Private/JJAnimReviewChecks.* | 포즈 DTO 기반 수치 검사 |
| Private/JJAnimReviewMontage.* | 슬롯·섹션의 경계 선택, 순수 튐 수치와 Markdown |
| Private/JJAnimReviewMontageCompat.cpp | 세그먼트·노티파이 엔진 정보, 클립 시각 변환과 샘플링 |
| `Private/JJAnimReviewFindings.*` | 검사 지적 묶기·원본/직전 비교·실패 판정·무시 본 패턴 |
| `Private/JJAnimReviewComparison.*` | 시간 대응 포즈 비교와 차이 구간 |
| `Private/JJAnimReviewEditing.*` | 주석 변경·로컬 포즈 지시 후보 계산과 필터 후 설명문 생성 |
| `Private/JJAnimReviewStore.*` | 출력 경계·잠금·transaction·복구·보존·클립 방향 및 이미지 저장 |
| `Private/JJAnimReviewNoteInput*` | 공용 여러 줄 입력, PNG/DIB 클립보드와 파일 첨부 예정 목록 |
| `Private/JJAnimReviewSheet.*` | 렌더 없는 프레임 선택·레이아웃 계산 |
| `Public/JJAnimReviewTargetTypes.h` | 에셋 배치·조건 DTO, 별도 JSON v2 |
| `Private/JJAnimReviewTargets.*` | 대상 검증, 거리, 검사 구간, Markdown 대상 줄 |
| `Private/JJAnimReviewTarget*Compat.cpp` | 공개 소켓/무기 기준 해석, Persona 모드와 세션 패널 |
| `Private/*Compat.cpp` | 에셋 샘플·Persona·주석 위젯·렌더 등 엔진 API 연결 |

## 상태 소유와 실행 계약

Entry는 공통 `Run`이며 UObject 작업을 game thread에서 동기 수행한다. 서비스 요청이 파일 저장소 잠금의 수명을 가진다. AnimSequence·AnimMontage와 프로필은 입력이며 수정·저장하지 않는다. 렌더용 preview scene과 컴포넌트는 캡처 경로가, 주석 탭의 표시 자원은 탭이 관리한다.

테이크 영속 상태는 `review.json`이 소유한다. `review.md`는 파생 요약이고 `pose.json`은 전체 포즈다. Store는 에셋별 원본·Loop·SkipChecks·JointStandard를 `clip.json`에 저장하고, 각 리뷰에 Clip 사본을 기록한다. 스켈레톤 설정 파일은 읽기 전용이며 EngineCompat가 경로를 정하고 Model이 기본값 병합·검증을 한다. 서비스 실행에는 상시 Tick이 없지만 GUI 주석·고스트 표시 중에는 preview scene PostTick callback을 사용한다. 탭 종료·표시 정리 시 연결을 해제한다.

## 클립 방향과 주석

`brief.json` v1은 에셋별 방향 원본이다. `FJJReviewBrief`는 schemaVersion, asset, text, images를 가진다. 탭은 읽었던 값과 현재 입력을 관리하고 저장 직전에 애니메이션 경로를 확인한다. 서비스는 저장소 잠금 안에서 Expected를 대조한 뒤 새 이미지들을 복사하고 .next 교체 저장을 수행한다. 실패 시 이번에 복사한 이미지를 정리한다. 성공 시 참조 없는 notes/brief 파일을 정리하고 최신 리뷰 요약을 갱신하며, 최신 포즈를 읽지 못해도 방향 저장은 유지한다. Store.Save는 방향 읽기 결과와 테이크별 마지막 프레임을 FJJReviewSummaryContext로 Model에 제공한다. 이전 열린 주석의 포즈 길이는 각 파일 앞 4KB에서만 읽는다.

`draft.json` v1은 에셋별 임시 글이다. 주석 탭은 입력칸마다 에셋 경로, 키, 원래 글을 소유한다. 키는 새 주석의 빈 문자열, 클립 방향의 `brief`, 기존 주석의 AnnotationId 중 하나다. 글 변경 후 1초 타이머를 한 번 예약하고 선택 전·클립 변경 전·닫기 시점에 바로 보관한다. 클립 변경 도중 보관이 실패하면 탭 메모리에 경로와 키를 보존하며, 돌아왔을 때 메모리의 글을 먼저 되살린다. Service와 Store는 검사 커맨드렛의 잠금과 독립적으로 키 하나를 반영하고 `.next`로 파일을 교체한다. 리뷰 생성·요약·테이크 정리는 임시 글에 접근하지 않는다.

입력 위젯은 PNG 바이트나 원본 파일 경로를 메모리에 보관한다. 주석 저장은 Apply가 결정한 AnnotationId로 이미지를 가져오고, 모든 이미지 저장이 성공한 경우에만 리뷰 transaction을 시작한다. 탭은 성공한 내용 편집 후 입력을 비우며 새로고침이나 행 상태 변경에서는 입력을 유지한다. 읽기 오류 중 선택 ID를 보존하며 방향 글 비교는 CRLF를 LF로 정규화한다. 외부 방향 변경과 입력 충돌을 안내한다. 포즈 지시 텍스트의 사람이 작성한 부분과 서명된 부모 공간 수치는 순수 Notes 함수에서 나눈다.

### AI 확인 요청 (R12)

영속 원본은 기존 review.json의 Annotations다. Author는 빈 문자열(사용자) 또는 ai, Reply는 사용자 답변이다. Notes::IsPendingAI는 author=ai, open, 빈 Reply·Images를 검사한다. AI의 열린 주석에 답변 또는 이미지가 있으면 답변됨이고 resolved이면 확인됨이다. 별도 상태 필드나 enum은 없다.

커맨드렛 -Notes는 Request.Notes로 전달한다. Service가 파일을 읽고 Notes::ParseAINotes가 형식과 중복을 검증한다. 포즈 샘플 이후 ValidateAINotes가 구간·본을 확인하고 저장소를 연다. SelectTake 이후 ApplyAINotes가 질문의 구간·본 집합·문장을 대조하여 기존 요청을 재사용하고 누락된 대기만 제거한다. 새 질문에는 현재 take/content와 새 ID를 부여한다. 인자 생략은 기존 목록 유지, none은 대기 삭제다. 모든 검증·적용 계산은 파일 및 UObject 없이 호출 가능하다.

Editing::Apply의 reply는 Reply·Images만 편집하며 Service가 새 이미지를 가져온 뒤 open으로 설정한다. 답변 글이 변경된 경우에도 open으로 설정한다. 기존 이미지 해제와 변경 없는 저장은 상태를 유지한다. 범위가 벗어난 AI 주석도 답변할 수 있다. 탭은 대기 행을 먼저 표시하며 원래 배열 순서를 유지한다. 답변 저장 성공 뒤 선택·글은 유지하고 첨부 예정 이미지만 비운다. 요약은 답변됨을 기존 지적에, 대기·확인됨을 별도 제목에 표시한다. 확인됨은 다음 take에 이월하지 않으며 CheckStatus는 검사로 결정한다.

### 모든 클립의 확인 요청 (R17)

Store는 기본 출력 폴더의 에셋별 최대 번호 테이크에서 review.json을 하나만 읽는다. 기존 JSON 변환·검증을 거치며 누락·저장 표시·경로 불일치는 읽지 못한 기록으로 센다. Service는 에셋을 로드하지 않고 패키지를 확인한 뒤 대기 요청만 뽑는다. 에셋 경로·시작 프레임·AnnotationId 정렬과 다음 항목 탐색은 위젯 없이 호출할 수 있다.

주석 탭이 목록을 소유한다. 탭을 열거나 목록을 펼치거나 목록의 새로고침을 누를 때 전체를 읽는다. 일반 탭 Refresh에서는 성공적으로 읽은 현재 Bundle의 항목만 교체한다. 답변을 저장하면 다음 탐색에 쓸 마지막 위치를 기억한다. 이동은 임시 글 저장을 먼저 거치고 최신 리뷰의 같은 ID가 여전히 대기 중이면 기존 Select로 연결한다. 오래된 요청을 발견하면 상태를 알리고 목록을 다시 읽는다. 다른 클립의 괜찮음은 행의 ContentId로 기존 편집 서비스를 호출하고 성공한 행만 뺀다.

## 상호작용 대상

에셋별 `targets.json`을 Store가 잠금 아래 읽고 검증한다. 엔진 어댑터가 본 이름과 로컬 변환으로 기준을 해석한 뒤 순수 Targets가 현재 포즈 및 직전 포즈의 검사 결과를 계산한다. 원본 포즈에는 세 대상 검사(box_contact, box_inside, partner_distance)를 적용하지 않는다. Findings는 메시지의 target 식별자로 개별 조건을 묶는다. Store는 리뷰 저장 후 take의 사본을 교체하며 주석 수정의 Markdown은 해당 사본을 읽는다.

주석 탭의 TargetPanel이 애니메이션별 transient RF_Transactional 상태 객체를 강하게 소유한다. 배치 모드는 Persona scene으로 열린 패널을 찾아 선택과 변형을 전달한다. 드래그는 재생을 멈추고 트랜잭션 안에서 상태를 수정하며 종료 후 저장을 예약한다. Undo/Redo 및 드래그 취소 뒤 다음 틱의 실제 값이 마지막 디스크 값과 다를 때만 저장된다. 디스크가 외부에서 바뀌면 새로고침을 안내한다. 패널은 대상이 있을 때만 표시 콜백을 연결하고, 탭 종료·에셋 변경에서 원래 상태를 정리한다.

targets.json v2는 Partners와 DistanceRules, 육면체의 partner 기준을 가진다. Model은 v1을 읽을 때 추가 필드만 빈 값으로 보완하며 저장은 v2다. TargetCompat는 메시·소켓을 해석하고 상대 포즈를 원본 키 시각에서 샘플한다. 패널 캐시는 애니메이션·메시별 샘플을 탭 진입/애니메이션 변경/새로고침까지 유지한다. 순수 PartnerScene은 장면 컴포넌트와 포즈를 결정한다. 검사·뷰포트·시트는 이 계산을 사용한다. 뷰포트는 살아 있는 내 본과 장면-월드 변환을 사용하며 시트는 장면 루트 XY를 뺀다. 상대 PoseableMesh는 탭 또는 시트 열이 소유하고 고스트의 본 매핑과 로컬 포즈 적용 경로를 재사용한다. `attach_me`의 자동 발 검사 제외는 Context와 Bundle.Clip에만 추가한다.

## 무기 검사와 표시

`JJAnimReviewWeapons`는 `ReviewWeapons/*.json` v1을 이름순으로 검증하고 스켈레톤과 클립이 일치하는 설정을 적용한다. `EngineCompat`는 스켈레톤 경로와 PhysicsAsset의 본별 모양을 제공한다. `body_overlap`과 모양 수집을 공유하며 무기 겹침은 기준 자세의 신체 겹침을 빼지 않는다. 계산은 저장 포즈의 컴포넌트 위치·회전만 사용한다. GUI에 적용하는 메시 오프셋은 별도다.

Run은 무기 검사를 원본 비교에서 제외하고 직전 테이크의 포즈를 현재 설정으로 검사한다. 주석 또는 클립 방향 저장도 현재 설정에서 `review.md`의 무기 요약을 얻는다. 설정과 체크박스 상태는 리뷰 저장 형식에 포함하지 않는다.

주석 탭의 대상 패널은 표시 중인 자동 무기 컴포넌트를 소유하며 기존 상자 표시와 포즈 갱신을 공유한다. 시트는 캡처 열마다 같은 부착 변환을 쓰며 무기 캡슐의 범위를 카메라 계산에 더한다. 이미 상자에서 표시한 메시가 있으면 자동 표시를 생략한다.

## 리뷰 생성 흐름

1. 경로를 정규화하고 Output이 `Saved/JJAnimReview/` 내부인지 검사한다.
2. AnimMontage이면 Profile·Output만 허용하고 에셋별 저장소 잠금을 확보해 몽타주 경계 경로로 분기한다. AnimSequence이면 선택적인 Notes 파일의 형식을 검증하고 애니메이션을 로드한다.
3. 프로필을 명시 DataAsset → 스켈레톤 JSON → 본 이름 추정 순으로 로드한다. 손상된 설정은 실행 오류다.
4. 소스 프레임 시각에서 CPU 포즈를 샘플링하고 `pose_md5_v2` 내용 ID를 계산한다. Notes 구간·본 검증 후 에셋별 저장소 잠금을 확보하고 clip.json·targets.json을 읽는다. 원본·Loop·Skip·JointStandard 변경을 검증하고 기존 take를 복구·읽는다.
5. 최신 내용이 같으면 최신 take 갱신, 달라지면 새 take 생성과 열린 주석 이월을 선택한다. Notes 인자가 있으면 선택된 take의 AI 확인 요청 목록을 적용한다.
6. 현재 설정·Context로 현재, 유효한 원본들, 직전 테이크 포즈를 각각 검사한다. Findings가 검사·본·단위·축별 지적을 묶어 원본 최대값/직전값과 비교한다. 원본에 없거나 10% 및 0.5cm/3deg를 모두 초과해 악화된 지적과 본 없는 결과를 CheckStatus에 반영한다. 같은 테이크 재검사는 기존 직전 테이크를 비교한다. 포즈 차이는 독립 TakeDifferences/PoseDifferences에 보관한다.
7. clip.json을 잠금 아래 스테이징 후 교체하고 리뷰·포즈를 저장한다. capture 요청이면 sheet 생성 후 이미지 경로 또는 경고를 반영해 다시 저장한다.
8. 보존 정책을 적용하고 경로·경고·종료 코드를 반환한다.

0은 검사 실패 없음, 1은 검사 실패 있음, 2는 경로·로드·잠금·저장 등의 실행 오류다. 경고만 있거나 캡처가 생략돼도 0일 수 있다.

## 포즈·검사·비교 정책

포즈는 source-frame 기반이며 component transform과 Raw root의 0초 대비 상대 root motion을 사용한다. JSON은 Euler 기반 DTO/schema v2를 사용하지만 내용 ID는 반올림한 quaternion 부호를 정규화하는 `pose_md5_v2` 정책이다. schema 번호와 해시 버전은 별개다.

검사는 foot_sliding·penetration·pop·pop_distance·joint_limits·joint_range·body_speed·arm_still·root_discontinuity·loop_mismatch·socket_drift·limb_direction·limb_flip·body_overlap 열네 종류다. 앞 10000샘플 제한과 근사/추정 경고를 결과에 남긴다. 내용 식별과 루프 끝점은 전체 포즈를 사용한다. PhysicsAsset joint limit은 swing/twist 근사이므로 물리 시뮬레이션의 완전 재현은 아니다. Limited 축만 검사하고, 결과는 (자식 본, 축)별 마지막 결과 인덱스를 기억해 같은 축의 연속 프레임만 한 구간으로 합친다(축이 번갈아 나와도 프레임마다 쪼개지지 않음). pop·pop_distance·root_discontinuity·limb_flip은 남는 튐의 두 샘플 또는 돌아오는 튐의 한 샘플 범위를 보존한다. EngineCompat가 기준 자세의 팔다리 축과 PhysicsAsset의 캡슐 근사 도형·기준 겹침을 순수 CheckContext에 채운다. Evaluate는 현재·원본·직전 포즈에 같은 컨텍스트를 사용하며 limb_direction 및 limb_flip 지적을 가운데 본으로, body_overlap 지적을 본 쌍별 with= 메시지로 묶는다.

`joint_range`는 Service가 고른 기준과 EngineCompat가 구성한 현재 스켈레톤의 컴포넌트 공간 기준 자세를 사용한다. `JJAnimReviewJointRange`가 기준 자세와 샘플을 측정하고, Checks가 TimeSeconds로 1/30초 지속을 확인한다. Findings는 같은 본·방향·기준값의 모든 구간을 보존한다. 원본과는 최대 초과량으로 비교하고, 직전 테이크와는 심한 구간부터 차례로 짝지어 비교한다. 인접 프레임 병합을 사용하는 다른 검사는 직전 결과와 비교해 합친다.

`body_speed`는 Checks에서 `joint_range`와 같은 적용 조건을 확인한다. `JJAnimReviewBodySpeed`는 컴포넌트 포즈의 두 끝으로 약 1/15초 평균 속도를 구해 부위와 좌우별 최대 창을 보존한다. Checks가 기준 대비 백분율로 등급을 정하고, Findings는 (검사, 본, 단위, 부위와 기준 속도)로 원본·직전 테이크와 비교한다. 같은 본을 쓰는 손목과 손, 골반 세 부위의 지적은 각각 표시한다.

`arm_still`은 `spine_05` 최단 회전 변화와 가슴에 상대적인 위팔·아래팔 방향 변화 중 큰 값을 각각 누적한다. 각 시작의 가장 짧은 0.4초 창을 검사하고 같은 팔의 겹친 창을 합친다. `limb_flip`의 축과 극은 팔이면 `spine_05`, 다리면 `pelvis` 회전을 뺀 공간에서 구하며 기준 본이 없을 때 컴포넌트 공간을 쓴다. `limb_direction`의 굽힘과 로컬 법선은 기존 공간에서 계산한다.

pop·pop_distance·root_discontinuity는 공통 벡터 초과분 계산을 사용한다. 위치와 회전 변화를 원본 프레임 분량으로 환산하며, pop_distance는 Pose의 부모 인덱스와 Context의 팔 Upper 본을 통해 자손까지 기준을 2배로 적용한다. limb_flip은 1/30초 기준의 스칼라 변화량과 두 구간 순변화를 비교한다. Markdown은 정렬된 지적 중 pop·pop_distance만 이름 기반 부위와 대표 지적의 최대값 프레임 범위로 묶고 모든 합계는 원래 지적 수를 유지한다. 커맨드렛의 -Assets는 인자 전체를 먼저 검증하고 Run을 순차 호출하며, 각 호출 종료 후 다음 클립 전 EngineCompat에서 가비지 컬렉션을 수행한다(A58).

테이크 차이는 시간 대응 component-space 포즈를 사용하고 root motion도 포함한다. 작은 차이 0.1cm / 0.5deg는 무시하며 JSON은 상위 10개 본과 최대 50개 구간을 보존하고 md는 구간 3개를 표시한다. 본 이름·순서·부모가 다르면 비교를 생략한다. 원본의 샘플링 속도가 다르면 pop의 프레임 간격 영향을 경고한다. R5 이전 폴더와 0 채움 take는 열거하지 않으며 보존·이전·삭제하지 않는다.

## 몽타주 경계

MontageCompat가 슬롯 세그먼트, 섹션 연결 및 노티파이를 읽는다. 순수 Montage::Boundaries에서 인접 세그먼트·반복·섹션 점프를 선택하며 자동 재생되지 않는 연결은 참고로 처리한다. 어댑터는 재생 속도 부호와 경계 방향을 반영하여 AnimSequence 샘플 시각을 결정하고 Sample을 호출한다. 순수 Compare는 RootLock으로 각 클립의 루트를 고정하고 공통 본의 부모 공간 회전·컴포넌트 위치 차이에서 인접 1/30초 움직임을 뺀다. 임계값은 15deg와 5cm다. 서비스는 잠금 아래 montage.md만 .next로 교체하고 실패 유무로 0 또는 1을 반환한다. 실행 오류는 2다.

## GUI 편집과 캡처

Persona extender가 AnimSequence 에디터마다 버튼을 추가한다. 툴바는 프로필 선택 UI를 제공하지 않으므로 명시 프로필은 콘솔·commandlet·library를 사용한다.

주석 편집 전 최신 content ID와 현재 샘플의 ID를 대조한다. 오래된 탭·변경된 에셋은 오류로 거부해 다른 포즈 버전에 주석을 붙이지 않는다. 추가 주석은 현재 프레임·선택 본을 사용하며 포즈 지시는 원본 샘플과 평가된 preview transform의 로컬 차이 후보를 만들고, GetBoneControllers의 직접 수정 본 이름으로 걸러 구조 데이터와 설명문을 함께 만든다. 루트 직접 수정 시 원본 비교 기준의 루트 잠금을 맞춰 루트 모션 모드 차이를 제외한다(A30/A32). preview 수정 자체를 원본에 저장하거나 자동 초기화하지 않는다. 본 수정 초기화 버튼은 Persona와 같은 트랜잭션 안에서 PreviewInstance만 Modify/ResetModifiedBone하며 Ctrl+Z를 지원한다. AnimGraph는 private 의존이다.

주석·고스트 UI는 기본 출력만 읽는다. 주석 ±2f 표시와 자홍색 이전 v2 포즈의 반투명 메시를 preview scene에 그린다. 고스트는 저장 포즈의 시간 보간이며 원본 메시·모프·클로스 시뮬레이션·에디터 상태 전체의 복원은 아니다.

캡처는 별도 preview scene·미리보기 메시·렌더 자원으로 sheet를 생성한다. 프레임 최대 24개, 각도 1–8개, 전체 레이아웃 상한으로 셀 크기를 제한한다. GUI/렌더링 또는 Preview Mesh가 없으면 이유를 남겨 생략한다. 동기 렌더/readback이므로 요청 시 지연이 있을 수 있다.

## 저장·복구·보존

저장 형식은 review v5, pose v2, clip v2다. R5의 `<에셋 이름>_<해시6>/take_<양의 정수>` 경로를 사용한다. 해시는 lowercase object path UTF-8의 MD5 앞 6자리이며 이름 대소문자는 유지한다. Model의 `PrepareJson`은 v2 리뷰를 v3로, 주석의 author·reply를 추가해 v4로, 프로필과 클립의 jointStandard를 추가해 v5로 올린다. 단독 및 리뷰 내장 clip v1은 jointStandard=auto로 메모리에서 보완한다. 구버전에 신설 필드가 이미 있으면 거부한다. 형식과 값을 검증한 뒤 정상 저장하는 파일만 새 버전으로 쓴다. 다른 asset 경로가 든 review.json·clip.json은 충돌 오류로 거부한다. 손상된 transaction은 asset을 대조한 `.previous`로만 복구한다.

`JJAnimReviewNotes.*`는 구간 검증, 주석 대상·범례·줄, 템플릿/사용자 그룹 병합, 그룹 JSON, 미참조 이미지 폴더 계산을 맡는다. 모두 합성 본·부모·주석·take 배열만으로 호출할 수 있다. `Frame`은 시작이며 `EndFrame=INDEX_NONE`은 단일 프레임을 뜻한다. 그룹 주석은 GroupName과 Bones 사본을 보존하며 단일 Bone 필드도 유지한다. 같은 그룹 이름의 사본이 여러 개면 md 범례는 합집합이고 원본 주석별 사본은 JSON에 남는다.

사용자 그룹은 `JJAnimReviewBoneGroupsCompat`가 `IPluginManager` BaseDir 아래 BoneGroups에서 읽고 명시 저장 때만 디렉터리·파일을 만든다. JSON v1은 skeleton 경로·그룹 이름·쪽·본만 저장한다. 시트 색은 쪽에서, 뷰포트 그룹 색은 고정 팔레트/이름 해시에서 계산하며 파일에는 색을 저장하지 않는다. 기준 본 16개 중 12개 이상이면 코드 내장 마네킹 8그룹을 적용하며 사용자 그룹은 같은 이름을 대체한다. 기본 그룹 삭제는 빈 override로 표현한다. 스테이징 파일을 쓴 뒤 교체하며 손상·경로 충돌은 덮어쓰지 않는다.

이미지는 Store가 잠금 안에서 고유 파일로 `notes/<AnnotationId>/`에 복사한 뒤 review transaction을 저장한다. 실패 시 고아 파일이 남을 수 있으나 다음 정상 정리에서 참조 없는 폴더를 제거한다. 이월·이월 주석 수정은 기존 경로를 유지한다. take 삭제 후 실제 남은 리뷰를 다시 읽어 이미지 참조 합집합을 계산하므로 삭제 실패한 take도 보호한다. 읽기/복구 실패 때 이미지 정리는 생략한다.

뷰포트 선의 Outer는 Persona preview actor다. 탭이 선택·애니메이션·메시 변경 델리게이트를 소유하고 소멸 시 해제한다. 주석/고스트/유효 그룹이 있을 때만 post-tick을 등록한다. 정점 색 칠하기는 LOD별 CPU 가중치와 섹션 본 맵으로 합성하며 본별 색 결과가 바뀔 때만 업로드한다. 토글·그룹 등 입력 변경 시에도 갱신한다. 원래 머티리얼 슬롯은 TStrongObjectPtr로 보호하고, 끄기·대상 없음·탭 종료·애니메이션/메시 변경 때 정점 색 덮어쓰기와 강한 참조를 해제한다. 지원 조건 불충족 시 BonesOfInterest 본 가중치 보기와 색 선으로 대체한다. Persona 자체의 본 가중치·모프 표시에는 양보한다. 메시 교체 뒤에는 새 메시 재질을 보존해 이전 메시 재질을 덮지 않는다. 시트는 열마다 별도 PoseableMesh를 등록해 ShowOnlyComponents로 선택하고 캡처 전 end-of-frame update와 렌더 flush를 보낸 뒤 모든 컴포넌트를 해제한다. 모든 선택 프레임의 합친 범위로 카메라 거리·높이를 고정한다. 그림자를 끄고 카메라 방향 조명·중립 색 보정을 쓰며, 그룹 선은 캡처 후 2D 투영한다. 등록 직후의 GPU 포즈 반영·실제 배경 밝기·토글 복원은 GUI 미확인이다.

저장소는 잠금 아래 읽기·복구·저장·정리를 수행한다. `.transaction`과 `.previous`를 이용해 중간 실패를 복구하며, 복구할 수 없는 손상은 오류로 중단한다. clip.json은 별도 설정 파일로 `.next`를 같은 디렉터리에서 교체한다. 잠금 해제 후 .writer.lock 삭제를 시도하며 다른 실행이 잡았으면 다음 종료 때 정리된다.

기본 보존 수는 10이다. 최신 take와 최신 리뷰의 열린 주석이 참조하는 `AuthoredTake`를 보호한다. 이월 사본만 있는 중간 take는 정리할 수 있다. 해결 상태의 원본은 최신 리뷰이며 과거 모든 사본을 동시에 수정하는 정책은 아니다.

`review.md`는 6000 UTF-8 바이트 예산과 항목별 생략 수를 사용한다. 고칠 것은 최대 20줄이며 본 없는 실패, 대상 검사 실패, 새 검사 실패, 나머지 실패, 새 검사 경고, 나머지 경고 순서로 표시한다. 본별 failed와 warning은 각 그룹에서 Measured/Threshold 순으로 정렬한다. 주석은 전체 글을 예산에 맞춰 표시하거나 생략하고 다음 항목을 시도한다. 비교 정보 없는 v2 기록은 기존 Checks를 즉석에서 묶는다. 원본 상세 결과는 JSON에 남는다.

주석 탭은 저장소를 읽기 전용으로 연다. 중단된 transaction을 발견하면 복구하지 않고, 같은 에셋의 리뷰 생성을 다시 실행하라는 오류를 낸다.

## 유지보수와 검증 경계

R8의 에디터 모듈 컴파일 및 DLL 링크는 성공했다. 기존 v2 리뷰의 실제 역직렬화와 마이그레이션, 원본·직전 검사 재평가, 오류 경로와 Markdown 예산은 Claude가 검증한다.

엔진 연결 변경은 `*Compat`와 `PORTING.md` 가정부터 확인한다. 순수 계산은 Model·Notes·Checks·Findings·Comparison·Editing·Sheet에 유지한다.

자동화 테스트는 `Private/Tests/`에 있다(Claude 작성). R1~R4-fix2 당시 Claude의 21개 headless 통과 기록은 R5 검증이 아니다. R5에서는 테스트를 작성·실행하지 않고 이름 규칙 기대값은 Claude가 갱신한다. R5 빌드·커맨드렛 결과는 shared handoff의 최신 Codex 항목을 따른다. GUI(툴바·주석 탭·고스트)와 실제 시트 렌더는 실행 검증하지 않았다.

## R6 표시 계산과 안전 조건

- `JJAnimReviewNotes`의 `GroupColor`, `UniqueGroupName`, `RestoreDefaultGroups`, `WeightedSegments`, `VisibleNotes`, `BoneColors`, `VertexColor`는 합성 배열·이름·가중치로 호출하는 순수 함수다. 기존 공개 DTO·함수 서명·저장 스키마는 유지한다.
- 이름 충돌은 템플릿과 사용자 목록을 모두 예약해 첫 빈 번호를 붙인다. 기본 복원은 템플릿 이름과 일치하는 빈 사용자 항목만 제거한다. 그룹 드롭다운과 칠하기 토글은 별개 상태다.
- `JJAnimReviewMeshCompat.cpp`는 공개 LOD0 섹션 BoneMap, CPU 잔존 skin weights, 엔진 머티리얼의 읽기 전용 검사를 담당한다(A22~A25). 선 필터는 표시만 바꾸며 pose.json·검사·포즈 지시·비교 수치를 바꾸지 않는다.
- 색 우선순위는 선택 주석 → 열린 주석(그룹 목록 순서, 같은 그룹은 주석 순서) → 선택 그룹 → 전체 그룹이다. 주석은 [시작−2, 끝+2]에서만 보이며 선택 여부는 해결 상태만 무시한다. 정점은 영향 본 색을 가중치 비례로 혼합하고 대상 밖 영향은 회색이다.
- post-tick에서는 현재 프레임의 본 색 결과를 비교한다. 정점 색 합성과 업로드는 결과/표시 입력이 바뀔 때만 한다. 유휴 때 callback 등록이 없다. Persona 객체는 약한 참조이고 저장 머티리얼·선 컴포넌트는 강한 참조다.
- 공개 SetVertexColorOverride_LinearColor/ClearVertexColorOverride를 사용한다. LOD의 정점 수 불일치·CPU 데이터 없음은 생략하고 상태를 쓴다. 정점 칠하기 경로는 머티리얼 사용 플래그 설정·CheckMaterialUsage·에셋 저장을 호출하지 않는다. dirty package 또는 미준비/실패 셰이더는 대체 경로로 내려간다.
- 포즈 지시는 항상 현재 프레임 하나이며 고친 본의 로컬 차이만 보존한다. 미지정 본 로컬 변환은 그대로이고 자식은 FK로 따라온다. 월드 위치 유지 관계와 앞뒤 프레임 연결은 텍스트와 작업 AI 판단이 필요하다.
- **소유·수명(A26~A29):** 모듈이 `TStrongObjectPtr<UMaterial>`로 세션당 하나의 임시 기본 머티리얼을 지연 생성·보유한다. 위젯이 Persona actor Outer의 `UPoseableMeshComponent`와 MID를 각각 강한 참조로 보유한다. 준비 중에는 컴포넌트를 만들지 않고, 컴파일 완료·유효/완전한 셰이더 맵 확인 뒤 모든 슬롯에 MID를 넣어 숨긴 채 등록한다. 저장 포즈를 현재 시각으로 보간하고 컴포넌트 공간→실제 메시 부모 기준 로컬 변환으로 넣어 갱신한 뒤 보인다. 그림자·충돌·선택·컴포넌트 Tick은 꺼져 있다. 끄기·take 변경·탭 종료·애니메이션/메시 변경에서 씬 제거·DestroyComponent 후 MID/컴포넌트 강한 참조와 포즈 버퍼를 놓는다. 모듈 종료는 탭을 먼저 닫고 기본 머티리얼을 놓는다. 별도 Tick·타이머 없이 기존 활성 post-tick에서만 컴파일을 확인하며 게임 스레드에서 기다리지 않는다. 실패는 상태 문구와 D23 선 고스트로 대체한다.
- **확인된 소스 사실/한계:** 기존 엔진 반투명 후보는 쓰지 않으며 사용 플래그 설정은 새 임시 기본 머티리얼에만 한 번 수행한다. `Config/DefaultEngine.ini`는 Substrate를 켠다. R7은 공개 `Substrate::IsHiddenMaterialAssetConversionEnabled()`가 true일 때 legacy 입력을 유지한 채 `ForceRecompileForRendering(Default)`로 비동기 작업을 제출해 전역 렌더 상태 재생성을 피한다. false이면 `PostEditChange`의 변환 뒤 같은 Default 호출로 작업을 제출한다. None 모드와 PostEditChange만으로는 숨긴 고스트의 셰이더 작업이 제출되지 않는다(UT21). 세션당 머티리얼 하나를 위해 네 사용 플래그를 유지한다. 새 Unlit Surface 재질에는 전달할 프로필 데이터나 기존 사용 컴포넌트가 없다(A29). 이 소스 근거는 실제 셰이더 성공·반투명 픽셀·저장 프롬프트 부재를 입증하지 않는다. 콘텐츠 브라우저/피커 노출, 패키지 dirty, 준비 중 화면·GC·해제는 GUI 확인 대상이다. 메시·선 고스트 모두 Notes::GhostBasis(컴포넌트 변환, 적용 루트 모션)를 쓴다(A31). LoopAndReset은 엔진의 0초~현재 추출분과 초기 루트로 보정하고, Ignore·루트 모션 꺼짐은 항등 적용분이며, 물리 본 시뮬레이션이 하나라도 있으면 공개 API로 보수적으로 보정을 생략한다. 엔진의 정확한 ShouldBlendPhysicsBones는 protected이므로 호출하지 않는다(D16). Loop의 이전 주기 누적·바닥 래핑 잔여분은 기준에 남고 경계·역재생·턴테이블·미러·Raw/압축 차이는 한계다. take 포즈 자체는 바꾸지 않는다. 관절 점은 캐시한 손가락·twist 필터를 거쳐 5px 주황색·depth 0으로 그린다.
- **검증 한계:** 머티리얼 속성 조회는 실제 픽셀의 정상 렌더를 입증하지 않는다. 메시 칠하기·GC 이후 복원·교체·밝기는 GUI 확인이 필요하다. R6에서 자동화 테스트는 작성·수정·실행하지 않았다. 실제 빌드 결과는 shared handoff의 R6 항목을 따른다.

- R7 호환 계층 JJAnimReviewPreviewCompat.cpp는 미리보기 수정 본 조회·초기화(A30), 고스트 기준에 넣을 적용 루트 모션(A31), 지시 비교용 루트 잠금(A32)을 담당한다. 새 순수 함수 Notes::GhostBasis와 Notes::FilterPoseInstructions는 에셋·에디터·렌더 없이 합성 입력으로 호출할 수 있다. 기존 Notes 함수 시그니처와 저장 스키마는 유지한다.
