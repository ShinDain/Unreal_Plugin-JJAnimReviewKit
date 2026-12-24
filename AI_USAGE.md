# AI 애니메이션 리뷰 사용 안내

애니메이션 생성·수정을 맡은 AI(Claude/Codex)가 따르는 규칙이다. 리뷰 도구는 에셋을 수정·저장하지 않는다. 결과는 `Saved/JJAnimReview/` 아래 리뷰 묶음과 몽타주 경계 보고서다.

## 수정 루프

작업 전에 같은 폴더의 열린 주석을 모두 읽는다. 사용자가 여러 클립에 공통인 지시를 한 클립에만 적을 수 있다. 다른 클립의 주석이라도 "공통", "모든 ○○ 동작"처럼 지금 클립에 해당하면 따르고, 어느 클립의 지시를 따랐는지 보고에 적는다.

```powershell
$Folder = '/Game/Ter/Player/Animations/Combat/Hammer/'
Get-ChildItem 'Saved/JJAnimReview' -Directory | ForEach-Object {
    $Take = Get-ChildItem $_.FullName -Directory -Filter 'take_*' | Where-Object { $_.Name -match '^take_\d+$' } | Sort-Object { [int]$_.Name.Substring(5) } | Select-Object -Last 1
    if ($Take -and (Test-Path "$($Take.FullName)/review.json"))
    {
        $Review = Get-Content "$($Take.FullName)/review.json" -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($Review.asset.StartsWith($Folder))
        {
            $Review.annotations | Where-Object { $_.status -eq 'open' } | ForEach-Object {
                $Note = $_
                $Messages = @($Note.replies | Where-Object { $_ })
                # v5 이하 기록은 다시 저장되기 전까지 사용자의 답이 reply 칸(글)과 AI 질문의 images(이미지)에 있다.
                if ($Review.schemaVersion -le 5 -and ($Note.reply -or ($Note.author -eq 'ai' -and $Note.images))) {
                    $Messages = @([pscustomobject]@{ author = ''; text = $Note.reply; images = $Note.images; frame = -1; endFrame = -1 })
                    $Note.images = @()
                }
                $Last = $Messages | Select-Object -Last 1
                if (!$Last) { $Last = $Note }
                $Range = $Messages | Where-Object { $_.frame -ge 0 } | Select-Object -Last 1
                if (!$Range) { $Range = $Note }
                $State = if ($Last.author -eq 'ai') { '답을 기다리는 중' } else { '사용자 지시' }
                "$($Review.asset.Split('.')[-1]) #$($Note.annotationId) $($Range.frame)-$($Range.endFrame)f [$State]"
                foreach ($Message in @($Note) + $Messages) {
                    $Speaker = if ($Message.author -eq 'ai') { 'AI' } else { '사용자' }
                    "$Speaker $($Message.text)"
                    $Message.images
                }
            }
        }
    }
}
```

1. 결과를 **AnimSequence**로 준비한다. Control Rig·Sequencer로 작업했다면 먼저 AnimSequence로 내보낸 뒤 리뷰한다(Level Sequence 리뷰는 아직 없음).
2. 커맨드렛으로 검사한다(사용자 없이 반복 가능, 렌더 불필요):

   ```text
   UnrealEditor-Cmd.exe "<Project>.uproject" -run=JJAnimReview -Asset=/Game/Anims/Walk.Walk -nullrhi -unattended -nosplash [-Profile=/Game/Review/WalkProfile.WalkProfile] [-Output=SessionA]
   ```

   대괄호는 선택 인자 표기다. `-Output`은 `Saved/JJAnimReview/` 아래 하위 폴더만 허용한다. 종료 코드: **0** = 실행 완료·실패 없음, **1** = 실행 완료·검사 실패 있음, **2** = 실행 오류(경로·프로필·저장소 문제). 파일을 열기 전에 종료 코드로 결과를 안다.
3. `review.md`를 먼저 읽는다. 설정·원본·Loop, 대상, 클립 전체 방향, 끈 검사 이유, 결과 합계, 사용자 지시, 고칠 것, 답을 기다리는 중·승인됨·끝난 지시, 원본에도 있음·사라짐, 경고·이미지, 테이크 차이 순서로 읽는다. `방향:`은 클립 전체에 적용되는 사용자의 지시이므로 구간 주석보다 먼저 읽고 `방향 이미지:`도 참고한다. `사용자 지시 (고칠 것)`의 열린 대화와 아직 남은 실패를 우선 반영한다. `답을 기다리는 중`은 사용자가 볼 차례다. `승인됨`은 사용자가 AI 답을 받아들였고, `끝난 지시`는 사용자 말에서 대화가 끝났다. 두 절의 항목은 다시 반영하지 않는다.
4. 수치·주석 전체가 필요할 때만 `review.json`, 포즈 원본이 필요할 때만 `pose.json`(크다, 수 MB)을 읽는다.
5. 승인된 작성 도구로 수정하고 같은 명령으로 다시 검사한다. 실패가 없고 사용자 지시를 모두 반영했으며 사용자가 볼 답만 남았다면 작업을 멈춘다. `Omitted`의 `notes`가 0이 아니면 멈추기 전에 `review.json`의 annotations를 확인한다. 어느 클립에 확인 요청이 몇 개 있는지 사용자에게 알린다. 해결 상태와 답변은 사용자가 관리한다.

6. 몽타주를 만들거나 구간을 바꿨다면 마지막에 몽타주 경계 검사를 한 번 실행한다.

여러 클립을 검사할 때는 한 번에 실행할 수 있다.

```text
UnrealEditor-Cmd.exe "<Project>.uproject" -run=JJAnimReview -Assets="/Game/Anims/Walk.Walk,/Game/Anims/Run.Run" -nullrhi -unattended -nosplash
```

`-Profile`과 `-Output`은 모든 클립에 공통으로 적용한다. `-JointStandard`를 지정하면 모든 클립에 같은 값을 저장한다. 원본·루프·끈 검사와 생략한 관절 기준은 각 클립에 저장된 `clip.json` 값을 사용한다. `-Asset`, `-Sources`, `-Loop`, `-Skip`, `-Notes`, `-Sheet`를 함께 주거나 빈 항목·중복 경로가 있으면 실행 전에 종료 코드 2를 반환한다. 목록 순서대로 검사하고 한 클립이 오류여도 계속 진행한다. 클립별 경로·종료 코드·결과 폴더 또는 오류와 전체 합계가 로그에 남는다. 전체 종료 코드는 가장 큰 값(2 > 1 > 0)이다.

## 사용자 확인 요청 남기기

- 검사 수치로 판정할 수 없고 사용자의 눈이 필요한 자세·타이밍, 두 요구가 충돌해 한쪽을 선택한 곳, 자신 없는 연결 구간에 남긴다. 작업 보고, 검사로 판정 가능한 문제, 스스로 고칠 수 있는 문제에는 남기지 않는다. 클립마다 보통 3개 이하로 한다.
- 무엇을 어떻게 했는지 한 문장, 사용자가 무엇을 판단하면 되는지 한 문장을 쉬운 한글로 쓴다. 본 이름과 수치 대신 몸 부위와 동작을 말한다. 예를 들어 "버튼에 손이 닿게 하려고 상체를 조금 더 숙였습니다. 너무 구부정해 보이지 않는지 봐 주세요."
- 사용자는 주석 탭의 **모든 클립의 확인 요청** 목록에서 질문을 읽고 차례로 답할 수 있다. 클립을 열기 전에도 질문의 뜻이 통하도록 어느 몸 부위나 동작을 확인할지, 사용자가 어떤 선택을 하면 되는지 적는다.
- 작업 끝의 마지막 검사에 `-Notes`를 함께 준다. JSON은 임시 폴더에 UTF-8로 작성한다. 다른 인코딩이면 오류 없이 한글이 `?`로 깨져 저장되므로, Windows PowerShell의 `Set-Content`에는 `-Encoding utf8`을 붙이고 저장 뒤 review.md의 질문을 확인한다. 절대 경로 또는 프로젝트 폴더 기준 상대 경로를 사용할 수 있다. 시트가 필요하면 주석을 저장한 뒤 시트를 만든다.

```text
UnrealEditor-Cmd.exe "<Project>.uproject" -run=JJAnimReview -Asset=/Game/Anims/Edited.Edited -Notes="C:/Temp/review-notes.json" -nullrhi -unattended -nosplash
```

```json
{
  "schemaVersion": 1,
  "notes": [
    {
      "frame": 12,
      "endFrame": 20,
      "bones": ["hand_l"],
      "text": "버튼에 손이 닿게 하려고 상체를 조금 더 숙였습니다. 너무 구부정해 보이지 않는지 봐 주세요."
    }
  ]
}
```

- 반영한 지시마다 한 번만 같은 대화에 답한다. `{"reply":"#A1B2C3","text":"오른발부터 나가도록 바꿨습니다. 순서를 봐 주세요."}`를 notes 배열에 넣는다. 번호는 표시된 앞부분 6글자 이상을 쓰며 #와 대소문자는 선택이다. 답변의 frame·endFrame을 생략하면 대화의 현재 구간을 유지한다. 답변에 bones는 쓰지 않는다.
- 새 질문은 최대 10개, 기존 지시의 답은 최대 50개다. 모든 항목에 앞뒤 공백을 뺀 1~300자 텍스트가 필요하다. 새 질문은 frame이 필수이고, endFrame을 생략하면 단일 프레임이다. bones를 생략하면 특정 본이 없는 질문이다. 구간·본·글이 같은 기존 질문은 유지한다. 끝난 대화에 단 답은 경고와 함께 건너뛰고, 번호가 없거나 여러 대화가 걸리거나 한 대화에 두 번 답하면 종료 코드 2다.
- 사용자의 말이 있는 대화는 `-Notes=none`에서도 유지된다. 목록에서 빠진 대화 중 사용자의 말이 없고 사용자가 볼 차례인 질문만 빠진다. AI는 대화를 해결 처리하지 않는다. 검사 실패(1)가 있어도 유효한 말은 저장된다.

- 에셋 폴더의 `draft.json`은 사용자가 아직 저장하지 않은 글이다. 사용자가 주석을 남겼다고 했는데 `review.md`에 없다면 그때만 확인하고, 쓰던 글이 있으면 사용자에게 저장을 요청한다. AI는 이 파일을 작업 지시로 사용하거나 수정하지 않는다.

## 플러그인 불편사항 남기기

리뷰 도구를 쓰다가 불편, 잘못된 지적, 빠진 기능, 오류를 겪으면 [Docs/FEEDBACK.ko.md](Docs/FEEDBACK.ko.md)를 읽고 그 문서의 방법대로 적는다. 적은 항목은 작업 보고에서도 알린다. 플러그인 코드는 고치지 않는다.

## 검사 13종 (기본 임계값, 프로필로 변경)

| id | 내용 | 기본 |
|---|---|---|
| `foot_sliding` | 바닥 기준 높이 차이 3cm 이하·수직 속도 10cm/s 이하인 접지 발의 수평 이동 | 2 cm |
| `penetration` | 관통 검사 본이 바닥 − 허용치보다 낮음 | 1 cm |
| `pop` | 앞뒤 구간의 움직임을 고려한 본 회전 튐 초과분 | 90 deg |
| `pop_distance` | 앞뒤 구간의 움직임을 고려한 본 위치 튐 초과분 | 20 cm (팔 40 cm) |
| `joint_limits` | PhysicsAsset 제약 각도 초과(있을 때만, swing/twist 근사) | 5 deg 여유 |
| `joint_range` | 기준 자세에서 측정한 관절·방향별 가동 범위 초과 | 추가 여유 0 deg |
| `body_speed` | 부위·좌우별 가장 빠른 1/15초 평균 속도 | 150% 경고, 200% 설정 등급, 추가 여유 0%p |
| `arm_still` | 0.4초 동안 몸은 크게 돌고 가슴 기준 팔 방향은 거의 고정됨 | 몸 120 deg 초과, 팔 5 deg 이하 (warning) |
| `root_discontinuity` | 앞뒤 구간의 움직임을 고려한 루트 모션 위치 튐 초과분 | 10 cm |
| `loop_mismatch` | 루프 에셋의 처음·끝 포즈 차이 | 2 cm |
| `limb_direction` | 팔꿈치·무릎의 로컬 굽힘 법선이 관절 축에서 벗어난 각도 | 60 deg (failed) |
| `limb_flip` | 팔은 가슴, 다리는 골반 기준으로 본 팔꿈치·무릎 극 방향의 순간 뒤집힘(1/30초 기준) | 40 deg (failed) |
| `body_overlap` | 지정한 팔다리와 몸 도형의 겹침에서 기준 자세 겹침을 뺀 깊이 | 3 cm (warning, UEFN 마네킹 failed) |

- 설정 우선순위는 `-Profile` DataAsset → 스켈레톤별 JSON → 본 이름 추정이다. 추정 결과에는 경고가 붙고 오탐일 수 있다. DataAsset 프로필은 직접 만들거나 저장하지 않는다. AI는 아래 설정 JSON을 작성할 수 있다. DataAsset에 `joint_range`·`body_speed`·`arm_still`이 없으면 메모리에서 기본값을 채운다. 이 검사들을 끄려면 `bEnabled`를 false로 둔다.
- `joint_limits`는 PhysicsAsset 제약을 swing/twist로 근사하며 Free·Locked 축은 제외한다. 검사별 `severity`가 failed 또는 warning을 정한다. 추정 프로필의 joint_limits 기본값은 warning이다. 메시지의 axis·angle·limit·motion을 확인한다. UEFN 마네킹 설정에서는 정상 클립에도 경고가 많아 꺼 두었다(`Disabled by profile`). 그래서 이 스켈레톤에서는 쇄골과 어깨 돌림의 꺾임을 보는 검사가 없다.
- limb_direction은 기준 자세 굽힘이 2도 이상인 팔다리의 가장 가까운 로컬 좌표축을 사용한다. 기준 굽힘이 15도 미만이면 클립에서 10도 넘게 굽힌 샘플로 부호를 정한다. 굽힘 35도 초과에서 임계 각도를 넘거나, 굽힘 10도 초과에서 임계값과 120도 중 큰 각도를 넘으면 지적한다. limb_flip은 양 샘플 굽힘이 20도 초과일 때 검사한다.
- pop·pop_distance·root_discontinuity는 한 구간만 크게 움직여 그대로 남는 튐과 한 프레임만 벗어났다가 돌아오는 튐의 초과분을 측정한다. 회전은 짧은 쪽 회전 벡터를 사용하고 위치·회전 모두 원본 한 프레임 분량으로 환산한다. limb_flip도 앞뒤 변화량과 두 구간의 순변화를 비교하며 1/30초 기준을 유지한다. 원본 간격 절반 미만인 마지막 샘플 간격은 제외한다.
- `limb_flip`은 팔에서 `spine_05`, 다리에서 `pelvis`의 회전을 뺀다. 기준 본이 빠진 팔다리는 컴포넌트 공간으로 검사한다.
- `arm_still`의 Measured는 겹친 구간 안에서 0.4초 동안 몸이 가장 많이 돈 각도다. 해당 창의 팔 각도는 `review.json`의 `message`에서 확인한다. 위팔과 아래팔 방향을 재므로 손목 회전과 손가락 움직임은 반영되지 않는다. 총을 안고 구르는 등 의도적으로 팔을 고정한 클립은 `-Skip="arm_still:이유"`로 생략할 수 있다.
- pop, pop_distance, limb_flip은 임계값의 절반 초과에서 warning, 임계값 초과에서 설정된 severity를 사용한다. pop_distance의 팔 기준은 찾은 upperarm과 모든 자손에 2배로 적용하며 쇄골은 기본 기준을 사용한다. root_discontinuity는 경고 단계를 추가하지 않는다.
- 두 굽힘 검사는 upperarm/lowerarm/hand, thigh/calf/foot의 _l/_r 이름을 사용한다. 목·손목·발목의 꺾임은 `joint_range`에서 검사한다. body_overlap은 PhysicsAsset의 캡슐·구·상자를 근사하여 팔/다리와 지정 몸 본의 쌍을 확인한다. 보고의 with=는 상대 본이다. 옷·무기는 고려하지 않는다. 일부러 몸에 손을 대는 동작이라면 먼저 -Sources를 지정하고 필요하면 -Skip="body_overlap:의도된 접촉"으로 이유를 남긴다. 사용할 본·축·도형 쌍이 없으면 생략한다.
- `bGroundFromClip`이 true이면 발 본별 클립 최저 Z와 수평 속도 상한 `EstimatedContactMaxHorizontalSpeedCmPerSecond`(기본 50cm/s)을 접지에 적용한다. 추정 프로필은 true다. false이면 설정된 바닥 높이와 수직 속도 기준을 쓴다.
- 검사는 앞 10000 샘플까지만 계산한다(경고로 표시). 내용 식별과 루프 끝점은 전체 포즈를 쓴다.

### 관절 가동 범위

`female`(여성), `male`(남성), `machine`(기계) 기준을 고른다. 제공하는 UEFN 마네킹 설정은 `female`이고 추정 설정과 생략한 프로필 설정의 기본값은 `none`이다. 어깨는 팔을 뒤로 뻗는 방향만 검사한다. 마네킹 본 이름과 컴포넌트 공간의 +Y 정면을 전제로 하며, 필요한 본이 없거나 ForwardYawOffset이 90이 아니거나 기준 자세가 선택한 범위에서 벗어나면 사유와 함께 생략한다.

사람 기준은 기본 범위를 20도 넘으면 경고, 35도 넘으면 기본 등급인 실패다. 팔꿈치·무릎·어깨 뒤로 뻗기와 기계 기준은 10도와 25도를 쓴다. `checks.joint_range.threshold`는 두 여유에 모두 더할 각도다. 초과 상태가 샘플 시각으로 1/30초 이상 유지된 구간만 기록한다. `손목 엄지 쪽 꺾임(기준 19) … 40.0deg / 35.0`은 기준을 40도 넘은 값이 1/30초 이상 유지됐고 허용 여유는 35도였다는 뜻이다. 각 구간은 별도 지적으로 표시하며 원본과 직전 테이크도 현재 기준으로 다시 검사한다.

| 기준값 | 자료 |
|---|---|
| 팔꿈치·무릎·아래팔 비틀기·고관절 앞뒤·발끝 내림 | [CDC 관절 범위, 20~44세 평균](https://archive.cdc.gov/www_cdc_gov/ncbddd/jointrom/index.html) |
| 손목 (남녀 공통) | [20~49세 120명 측정](https://synapse.koreamed.org/articles/1122791) |
| 고관절 돌림 | [Fan 2014 등 정리표](https://pmc.ncbi.nlm.nih.gov/articles/PMC8167346/table/table1-1941738120953418) 검색 요약 |
| 목 앞뒤·허리 앞뒤와 옆·고관절 벌림과 모음·어깨 뒤로·허리 돌림 | 검색 요약의 대표값. 허리 돌림은 보고 범위 41~81도 안의 50도 |
| 목 옆과 돌림·발끝 올림·발목 옆과 종아리 축·기계 전체 | 자료 없이 정한 임시값 |

### 부위별 속도

`body_speed`는 `joint_range`와 같은 여성·남성·기계 기준을 쓴다. 마네킹 본, 정면, 기준 자세 조건을 공유하며 생략 사유도 같다. 각 시작점에서 약 1/15초를 채우는 가장 짧은 창을 실제 샘플 시각으로 찾고, 부위와 좌우별로 가장 빠른 창 하나를 기록한다. 창을 채울 수 없는 클립은 생략한다. 손과 발의 선속도는 골반에 대한 상대 속도다. 한 프레임 튐은 `pop`과 `pop_distance`가 검사한다.

선택 기준의 최고 속도(인간 기준은 사람 최고 속도)를 100%로 두고, 150%를 넘으면 경고, 200%를 넘으면 설정 등급(기본 실패)을 사용한다. `checks.body_speed.threshold`의 추가 여유(%포인트)는 두 경계에 똑같이 더한다. 몸 이동(수평), 위로 뛰어오름(+Z), 몸 전체 회전은 대시·점프 거리와 회전량이 게임 설계값이므로 경고까지만 낸다. 의도된 빠르기는 `-Skip="body_speed:강공격의 빠른 손목 연출"`처럼 기록할 수 있다.

`- failed body_speed hand_r 손목 속도(기준 1000도/s) 52–54f 241.0% / 200.0`은 오른쪽 손목의 가장 빠른 창이 원본 52~54프레임이며 평균 속도가 기준의 241%로 실패 경계 200%를 넘었다는 뜻이다. 실제 속도는 `review.json`의 검사 메시지에서 확인한다.

기준 자료는 대부분 순간 최고 속도이며 아래 근거는 기존 스크립트 조사 요약을 따른다. 여성이 별도 값을 쓰는 부위는 몸 이동과 위로 뛰어오름이다.

| 기준 | 자료 |
|---|---|
| 몸 이동 남성 12.4 m/s, 여성 9.7 m/s | 남성은 [볼트 최고 속도](https://en.wikipedia.org/wiki/Footspeed), 여성은 엘리트 단거리 평균 범위 상단(출처 문헌 미확인) |
| 손 12 m/s | [아마추어 복싱 훅 측정](https://pmc.ncbi.nlm.nih.gov/articles/PMC9798280/) |
| 팔꿈치 2450, 허리 910, 무릎 1890 도/s | [투구 동작](https://pmc.ncbi.nlm.nih.gov/articles/PMC3445080), [킥 동작](https://jssm.org/jssm-01-72.xml-Fulltext) |
| 손목 1000, 아래팔 비틀기 2200 도/s | [근로자 손목과 아래팔 측정](https://stacks.cdc.gov/view/cdc/204524) |
| 목 780 도/s | 최대 돌림 중앙값(출처 문헌 미확인) |
| 위로 뛰어오름·몸 전체 회전·어깨·고관절·발목·발·기계 전체(남성의 2배) | 자료 없이 정한 임시값 |

## 무기 검사와 설정

스켈레톤과 클립 경로에 맞는 `ReviewWeapons/*.json`이 있으면 다음 검사와 `무기` 요약이 추가된다. 직전 테이크도 현재 무기 설정으로 검사하며 원본 비교에서는 무기 검사를 제외한다. `review.md`에서 사용자 주석부터 확인한 뒤 실패·경고를 읽는다. `review.json`의 개별 구간과 시트로 실제 접촉을 확인한다.

1. `weapon_hold`는 손 본에 둔 점에서 손잡이 캡슐 표면까지의 거리를 cm로 보고한다. 항상 쥐는 구간에서는 손과 무기가 맞물리도록 손이나 무기 본을 고친다. `release`는 거리 `maxCm` 초과 `releaseCm` 미만이 0.1초 이상 이어질 때 지적한다. 의도적으로 놓는 동작은 이 구간에 어정쩡하게 머무르지 않는지 확인한다. 총 조준 클립의 눈과 조준선 거리에도 같은 검사 방식을 사용한다.
2. `weapon_overlap`은 무기 캡슐이 몸의 PhysicsAsset 모양에 묻힌 깊이다. 기본 5cm 초과는 경고, 8cm 초과는 실패다. 무기 모양과 본 이름으로 접촉 위치를 찾은 뒤 손잡이 접촉을 유지하며 포즈를 조정한다.
3. `weapon_floor`는 관통 검사와 같은 높이에서 무기 캡슐이 바닥 아래로 내려간 깊이다. 기본 3cm 초과는 경고다. 무기를 짚는 동작처럼 의도된 접촉은 `-Skip="weapon_floor:망치로 바닥을 짚는 동작"`으로 남긴다. 의도적으로 손을 놓아 `weapon_hold`를 생략할 때도 검사 이름과 이유를 남긴다. `attach_me` 대상에 붙는 클립에서는 발 관통 검사와 함께 무기 바닥 검사를 자동으로 생략한다.

무기 모양은 캡슐 근사다. 1~2cm 차이로 고칠지 판단하기 어렵다면 시트를 확인한다. 이 검사의 범위는 점 거리와 캡슐 접촉이다. 손목 각도, 손가락 접촉, 리뷰 포즈에 빠진 60fps 원본 프레임, 무기끼리의 겹침은 다루지 않는다. 구간 번호는 리뷰 포즈의 `SourceFrame`이다.

### ReviewWeapons v1 작성

AI가 플러그인의 `ReviewWeapons/<이름>.json`을 작성한다. `Rifle.json`과 `Hammer.json`을 예제로 삼는다. `skeleton`은 스켈레톤, `mesh`는 StaticMesh 또는 SkeletalMesh의 오브젝트 경로다. 실제 메시의 길이·두께와 손잡이 위치를 재고, 무기가 붙는 `bone` 기준의 cm 좌표로 변환해 적는다.

| 필드 | 값 |
|---|---|
| `schemaVersion`, `name` | 버전 `1`과 표시 이름 |
| `skeleton`, `mesh`, `bone`, `clips` | 오브젝트 경로 두 개, 부착 본 이름, 클립 오브젝트 경로 와일드카드 목록 |
| `locationCm`, `rotationDegrees` | 메시 표시 오프셋. 기본값은 0이며 회전은 x=Roll, y=Pitch, z=Yaw |
| `shapes[]` | `name`, `startCm`, `endCm`, 양수 `radiusCm` |
| `holds[]` | `name`, `kind` (`always` / `release`), 측정 본 `bone`, `startCm`, `endCm`. 선택 필드는 `boneOffsetCm` (기본 0, 측정 본 기준), `radiusCm` (0), `maxCm` (3), `releaseCm` (12), `severity` (`failed` 기본 / `warning`), `clips` (생략 또는 빈 목록이면 모든 일치 클립) |
| `ignoredBones` | 몸 겹침에서 제외할 본 와일드카드. 기본값은 빈 목록 |
| `overlapWarningCm`, `overlapFailCm`, `floorWarningCm` | 기본값 5, 8, 3cm |

벡터는 `{"x": …, "y": …, "z": …}`로 적는다. `shapes`와 `holds`의 선분 좌표는 부착 본 기준이고 표시 오프셋은 검사에 적용하지 않는다. 클립과 본 와일드카드는 대소문자를 구분하지 않는다. 일치하는 설정을 모두 적용한다. 파일 간 무기 이름과 파일 안의 모양·홀드 이름은 각각 겹치지 않게 쓰고, 이름에 ` | `를 넣지 않는다. 무기 파일 하나라도 잘못되면 커맨드렛은 파일명·이유와 종료 코드 2를 반환한다.

## 클립 정보와 캐릭터별 설정

모캡에서 새 AnimSequence를 만들었다면 첫 검사부터 원본을 지정한다. 예시는 PowerShell에서 실행한다. Git Bash에서는 /Game 경로의 자동 변환을 피하도록 `MSYS_NO_PATHCONV=1`을 설정한다.

```text
UnrealEditor-Cmd.exe "<Project>.uproject" -run=JJAnimReview -Asset=/Game/Anims/Edited.Edited -Sources="/Game/Mocap/A.A,/Game/Mocap/B.B" -Loop=oneshot -Skip="foot_sliding:매달린 자세;penetration:공중 동작" -nullrhi -unattended -nosplash
```

- `-Sources=none`으로 원본 목록을 비운다. 원본은 로드 가능한 AnimSequence이며 자기 자신을 가리킬 수 없다.
- `-Loop=auto`는 에셋의 bLoop, `loop`는 항상 루프 검사, `oneshot`은 루프 검사 생략이다.
- `-JointStandard=auto`는 프로필 기준을 사용한다. `none`은 `joint_range`와 `body_speed`를 함께 생략하며 `female`, `male`, `machine`은 두 검사에 적용할 클립 기준을 지정한다. 값은 대소문자를 구분하고, 잘못된 값은 저장 없이 종료 코드 2를 반환한다.
- `-Skip=none`으로 끈 검사 목록을 비운다. 검사 ID마다 이유를 적고 항목은 세미콜론(`;`)으로 나눈다. 쉼표 뒤에 알려진 검사 ID와 콜론이 이어지면 종료 코드 2를 반환한다. `pop:사격 반동, 의도됨`처럼 이유에 쓰는 일반 쉼표는 허용한다.
- 각 값은 에셋 폴더(`-Output` 사용 시 해당 출력)의 `clip.json` v2에 저장된다. v1은 읽을 때 관절 기준에 `auto`를 채우고 다음 저장에서 v2가 된다. 인자를 생략하면 저장값을 유지한다. 콘솔·Python·툴바도 저장값을 사용한다. 파일은 커맨드렛으로 변경한다.
- 설정 파일은 플러그인 `ReviewProfiles/<스켈레톤 이름>_<해시6>.json`이다. 해시는 소문자 스켈레톤 오브젝트 경로 UTF-8의 MD5 앞 6자리이며 이름의 영숫자 외 문자는 `_`로 바꾼다. `SK_UEFN_Mannequin_d70fe3.json`을 참고한다.

```json
{
  "schemaVersion": 1,
  "skeleton": "/Game/Characters/SK_Character.SK_Character",
  "settings": {
    "jointStandard": "female",
    "bGroundFromClip": true,
    "footBones": ["foot_l", "foot_r"],
    "ignoredBones": ["ik_*", "*_twist_*"],
    "checks": { "joint_limits": { "severity": "warning" } }
  }
}
```

설정과 검사 필드는 생략하면 기본값을 쓴다. 예를 들어 joint_limits의 threshold는 5로 유지된다. 잘못된 필드·검사·타입·스켈레톤·등급·관절 기준은 실행 오류(2)다. IgnoredBones는 대소문자 없는 와일드카드이며 pop·pop_distance·loop_mismatch·joint_limits의 자식 본·joint_range와 body_speed의 결과 본·limb_direction과 limb_flip의 가운데 본·body_overlap의 양쪽 본·테이크 차이에서 일치하는 본을 제외한다. 직접 지정한 발·관통 본은 검사한다. `-Skip="pop:이유"`는 회전 검사만 끄며 위치 검사는 `pop_distance`로 따로 지정한다.

## 실패 판정과 알려진 한계

- 본이 있는 검사 지적은 (검사, 본, 단위, 축)별 최대값을 비교한다. 관절 가동 범위는 구간마다 비교한다. 원본들 중 최대값보다 10% 초과이고 동시에 단위별 최소 차이(길이 0.5cm, 부위별 속도 0.5%p, 각도 3deg)를 넘는 경우, 또는 원본에 없던 지적을 실패/경고에 반영한다. 본 이름 없는 실패·경고도 반영된다. 원본에 있던 지적은 합계로 접는다. 유효한 원본이 없으면 모든 지적을 반영한다.
- 직전 테이크 역시 현재 설정으로 다시 검사하므로 새로·나빠짐·나아짐·그대로·사라짐을 확인할 수 있다. 기존 실패가 그대로이면 계속 실패다. 최초 지적 테이크도 남긴다.
- 본·검사·단위·축별 최대값을 비교하므로 사용하지 않은 원본 구간의 문제도 기준이 된다. 다른 프레임에 생긴 문제도 그 최대값보다 나쁘지 않으면 접힌다. 원본이 임계값 바로 아래라면 작은 악화도 새 실패가 될 수 있다.
- pop·pop_distance·root_discontinuity는 원본 프레임당 초과분을 사용하므로 30fps와 60fps에 같은 임계값을 적용한다. 샘플링 속도가 다른 원본과 지적을 비교할 때는 review.md의 경고에 주의한다. 읽지 못한 원본 또는 본 이름·순서·부모 구성이 다른 원본은 비교에서 제외한다. 루프 원본만 루프 검사 기준에 사용한다.
- 타격처럼 팔을 한 프레임에 확 뻗는 연출은 기성 클립에서도 실패할 수 있다. 의도된 동작이면 `-Sources`로 원본을 주거나 `-Skip`에 검사별 이유를 적는다.
- 위치 튐의 기본 기준은 몸·다리 20cm 초과에서 실패, 10cm 초과에서 경고이며 팔은 각각 40cm와 20cm다. 주변이 빠르게 움직이는 순간에는 그 움직임만큼 더 큰 튐이 있어야 검출된다.
- 프로젝트의 기본 목표 프레임이 30fps이면 60fps로 만든 AnimSequence의 프레임 수를 짝수로 맞춘다. 홀수 프레임의 저장 에셋을 여는 순간 에디터가 assert로 종료된 사례가 있었다(2026-12-23).

## 테이크와 주석 규칙

- 테이크 = 애니메이션 내용 버전(`pose_md5_v2` 포즈 해시). 내용이 같으면 최신 테이크를 갱신하고, 바뀌면 새 테이크(`take_2` …)를 만든다. 수정 없이 반복 검사해도 테이크가 늘지 않는다.
- 범위와 본·그룹을 가진 첫 말 뒤에 답을 시간순으로 저장한다. 현재 구간은 구간을 지정한 마지막 말에서 가져온다. 열린 대화는 같은 번호로 다음 테이크에 넘어간다. 클립 길이가 달라진 구간은 지시 의도와 현재 동작으로 다시 해석한다. 해결 표시는 사용자가 주석 탭에서 한다.
- 클립 전체 방향은 에셋 폴더의 `brief.json` v1과 `notes/brief/` 이미지에 저장된다. 사용자가 주석 탭에서 작성하며 AI는 요청받은 경우에만 이 파일을 수정한다.
- 보존 기본 10개. 최신 테이크와, 최신 테이크에 열린 주석의 작성 테이크는 지우지 않는다.
- 테이크 차이는 차이가 큰 부위부터 요약에 다섯 줄, JSON의 `takeDifferences`에 전체를 기록한다. 위치는 컴포넌트 공간 cm, 회전은 부모 본 기준 도다. 1cm 또는 3도를 넘긴 첫 프레임과 마지막 프레임을 표시한다. 같은 절대 시각을 비교하므로 길이가 달라진 부분은 시간 이동도 수치에 포함한다. 비교는 검사 등급과 종료 코드에 영향을 주지 않는다. v1 해시의 이전 포즈는 비교할 수 없다.
- 포즈 결과의 손·발 이동과 팔꿈치·무릎 굽힘에서 사용자의 의도를 읽는다. 포즈 지시의 `moveCm`과 `rotationAxis`·`rotationDegrees`는 부모 공간 값이며 루트는 컴포넌트 공간이다. 회전은 `새 회전 = 차이 * 원래 회전` 순서다. 관측된 자세의 의도를 참고해 적용한다.
- `.transaction` 파일이 있는 테이크는 읽지 않는다. 같은 명령을 다시 실행하면 저장소가 복구한다. 손상 오류가 반복되면 오류가 가리키는 테이크 폴더를 원본 보존한 채 에셋 폴더 밖으로 옮기고 다시 실행한다.

## 토큰 절약 규칙

- 상호작용 대상 육면체와 상대 캐릭터는 사용자가 애니메이션 에디터의 주석 탭에서 배치한다(D33). 사용자 요청 없이 AI는 `targets.json`을 만들거나 고치지 않는다. 에셋 폴더의 v2 파일(v1 읽기 호환)을 읽어 검사하고 테이크 사본으로 당시 배치를 확인한다. 별도 `-Output`을 선택하면 기본 출력 폴더에 배치한 대상은 적용되지 않는다.
- `box_contact`는 본을 반지름 cm의 구로 보아 지정한 면/전체 표면과의 간격이 허용값을 넘을 때 실패한다. 떨어짐은 간격 양수, 파고듦은 음수다. `box_inside`는 허용 깊이를 넘는 구의 침투를 표시한다. 반지름을 조정해 손목 본과 손바닥 사이 두께를 반영한다. 세 대상 검사(`box_contact`, `box_inside`, `partner_distance`)는 원본 클립과 비교하지 않으며 직전 테이크는 현재 배치로 다시 검사한다.
- 필요하면 `-Skip="box_contact:접촉 제외;box_inside:침투 제외"`로 끈다. 육면체 자체의 애니메이션은 지원하지 않으며 본 구 검사로 살·갑옷의 겹침을 놓칠 수 있다. 탭을 닫은 뒤 Undo는 파일에 반영되지 않는다. 애니메이션을 고친 후 새로고침하기 전에는 바닥 육면체 위치가 어긋날 수 있다.
- `partner_distance`는 `Bone`(내 본)과 메시지에 적힌 상대 본 사이 거리가 구간 내 `MaxCm`를 초과한 실패다. 연속 프레임은 최댓값으로 묶인다. `-Skip="partner_distance:거리 제외"`로 끌 수 있다. `attach_me`가 있으면 `foot_sliding`·`penetration`이 자동으로 제외되고 review.md의 끈 검사에 이유가 나타난다.
- 상대와의 몸 겹침 검사는 없다. 선택한 본 사이의 거리만 확인한다. 게임 부착 설정, 몽타주 구간·속도·블렌드는 반영하지 않는다. 상대 클립을 수정하면 탭을 새로고침한다. 게임 부착 순간의 고정 방향은 회전 값으로 맞춘다. 부착되는 쪽의 루트 고정은 게임에서 그 루트 모션이 버려진다는 미검증 가정에 따른다(A47).
- review.json은 schema v6, pose.json은 v2다. v2~v5 리뷰는 읽을 때 메모리에서 보완하고 실제 다시 저장하는 테이크만 v6이 된다. 기본 경로는 `Saved/JJAnimReview/<에셋 이름>_<소문자 경로 MD5 앞6>/take_1/`이고 숫자로 최신을 고른다. 이름 대소문자는 유지하며 영숫자 외 문자는 `_`다. 예전 긴 폴더·0 채움 take를 읽거나 정리하지 않는다.
- `#A1B2C3 4–12f [왼팔]`은 4~12프레임 구간이다. `8f`는 단일이다. 그룹 범례는 검사 결과 뒤에 한 번 나오며 본 목록은 주석 작성 당시의 사본이다. 같은 그룹 이름의 서로 다른 사본이 있으면 범례는 합집합이며 개별 사본은 review.json의 `annotations[].bones`로 확인한다. 그룹 파일을 고쳐 과거 주석을 재해석하지 않는다.
- 시트의 선은 미리보기 메시 LOD0의 스킨 가중치 본만 가장 가까운 가중치 조상과 연결한다(메시 정보가 없으면 모든 본). 포즈 원본·검사·차이 수치는 전체 본을 유지한다. 색은 파랑=왼쪽, 빨강=오른쪽, 초록=가운데, 노랑=그 프레임의 주석 대상이다. `front-relative yaw 0`이 정면이며 마지막 행은 elevated다. 그룹 메시 칠하기는 사용자 화면 전용으로 시트에 포함되지 않는다.
- 첨부 이미지는 `annotations[].images`의 에셋 폴더 기준 `notes/<id>/<file>` 상대 경로다. review.md에는 경로만 나오며, 설명만으로 부족할 때만 연다. 이월은 같은 파일을 참조하므로 take 밖의 notes를 옮기거나 임의로 정리하지 않는다. 사용자 그룹을 공유할 때 플러그인의 BoneGroups 파일도 함께 보존한다.
- 편집 뒤 재생성 전 주석 저장은 거부된다. 포즈·Notify 시작 시각은 take 식별에 포함되고, 커브·Notify 이름 자체는 포함하지 않는다. 일반 순서는 리뷰 묶음 생성 → 탭 새로고침 → 주석이다.

- `review.md`(최대 6000 UTF-8 바이트)만으로 판단할 수 있으면 다른 파일을 열지 않는다.
- 고칠 것은 본 없는 실패를 먼저 표시하고, 이어서 대상 검사 실패(`box_contact`, `box_inside`, `partner_distance`), 자세 검사 실패(limb_direction, limb_flip, body_overlap, joint_range, body_speed), 나머지 실패, 자세 검사 경고, 나머지 경고 순서로 최대 20줄까지 표시한다. 각 그룹 안에서는 임계값 대비 비율이 큰 순서다. pop과 pop_distance의 같은 검사·단위·등급·부위 지적은 대표 본의 최대값 프레임 범위와 겹치거나 1프레임 이내면 한 줄에 `외 N개 본`으로 묶는다. 결과·남은 지적·생략 수는 묶기 전 지적 개수이며 JSON에서 개별 본을 확인할 수 있다. 주석은 문장을 자르지 않으며 예산을 넘는 항목을 생략하고 다음 항목을 시도한다. 통과 합계 옆에 skipped 검사 이름·개수를 표시한다.
- 이미지(`sheet.png`)는 **사용자가 연기·느낌 판단을 요청했을 때만** 연다. 기계적 오류는 숫자로 판단한다.
- 커맨드렛에서 `-Sheet`를 주면 시트를 건너뛰고 이유가 경고에 남는다. 시트가 필요한 경우 AI는 창 없는 에디터로 시트를 만들 수 있다(2026-12-23 Claude 확인). 사용자 에디터가 열려 있으면 실행 전에 알린다.

  ```text
  UnrealEditor.exe <uproject> -ExecutePythonScript=<스크립트> -RenderOffscreen -unattended -nosound -nosplash
  ```

  스크립트에서 다음과 같이 요청하고 종료한다.

  ```python
  import unreal
  unreal.JJAnimReviewLibrary.create_review_with_sheet(경로, "", 출력, unreal.JJReviewCaptureSettings())
  unreal.SystemLibrary.quit_editor()
  ```

  `경로`와 `출력`은 AnimSequence 오브젝트 경로와 출력 문자열로 지정한다.
- 시트의 정면은 UE 마네킹의 메시 +Y를 가정한다(`ForwardYawOffset=90` 기본). 명시 프로필의 `Settings.ForwardYawOffset`으로 덮어쓴다. `YawDegrees`는 그 정면 기준 각도이며 마지막 각도는 항상 elevated다. 각도가 하나면 그 한 장도 elevated다.

## 몽타주 경계 검사

```text
UnrealEditor-Cmd.exe "<Project>.uproject" -run=JJAnimReview -Asset=/Game/Anims/AM_Example.AM_Example -nullrhi -unattended -nosplash
```

AnimMontage 경로를 커맨드렛, 콘솔의 JJAnimReview.Create 또는 Python create_review에 전달한다. 선택 인자는 -Profile과 -Output이며 -Sources, -Loop, -JointStandard, -Skip, -Notes, -Sheet 및 create_review_with_sheet 요청은 실행 오류(2)다. 결과는 에셋 폴더의 montage.md 하나이며 매 실행 교체한다. 종료 코드 0/1/2는 클립 검사와 같다.

- 기존 몽타주의 튐은 작업자가 의도했을 수 있다. 자신이 만들거나 바꾼 구간 밖의 튐은 그대로 두고, 수정 요청이 없으면 결과만 알린다. 몽타주에 확인 요청 주석을 남길 수 없으므로 물을 것은 작업 답변에 적는다.

- 고칠 것에는 슬롯, 경계 시각, 앞·뒤 클립과 소스 프레임, 가장 큰 회전(15deg 초과) 및 위치(5cm 초과) 튐 또는 0.02초 초과 빈 구간을 표시한다. 양쪽 클립 내 1/30초 움직임의 큰 값을 경계 차이에서 뺀다. 자동 섹션 연결로 이어지지 않는 경계는 참고에 적으며, 없는 클립·가산 클립 등은 비교 안 함으로 표시한다.
- 구성에는 세그먼트와 재생 속도·반복·섹션 연결, 노티파이에는 첫 슬롯 기준 시각과 클립 프레임(구간 노티파이는 시작과 끝)을 적는다. 6000 UTF-8 바이트 상한과 생략 수를 확인한다.
- 접촉 순간을 시트에 넣으려면 montage.md의 노티파이 줄에서 클립 프레임을 읽고 클립별 JJReviewCaptureSettings의 frames에 0, 마지막 프레임과 함께 넣는다. frames를 지정하면 자동 프레임 선택은 사용하지 않는다.
- 각 AnimSequence의 검사도 따로 실행한다. 몽타주 검사에서는 다른 몽타주와의 블렌드, 코드의 JumpToSection, 재생 중 속도 변경, 블렌드 구간 포즈를 고려하지 않는다. 메시 위치를 코드가 옮기는 몽타주는 위치 튐이 게임과 다를 수 있다.

## 다른 진입점

- 에디터 콘솔: `JJAnimReview.Create <AnimSequence 또는 AnimMontage> [Profile or -] [Output]`(검사만), `JJAnimReview.Sheet <AnimSequence> [Profile or -] [Output]`(검사 + 시트).
- 에디터 Python(게임 스레드): `unreal.JJAnimReviewLibrary.create_review(asset, profile, output)`, `create_review_with_sheet(asset, profile, output, settings)` → (종료 코드, 테이크 폴더, 오류). asset·profile·output은 경로 문자열이다.
- 애니메이션 에디터 툴바: "리뷰 묶음 만들기"(검사 + 시트), "리뷰 주석"(주석 탭).

주석 탭과 고스트는 기본 출력 폴더(`-Output` 없음)의 리뷰 묶음만 읽는다. 유지보수는 `AGENTS.md`, 엔진 가정은 `PORTING.md`를 따른다.

## 포즈 지시 읽는 법 (R7)

포즈 지시는 구간 설정과 무관하게 현재 프레임 하나에 기록된 **그 프레임의 목표 포즈**다. `review.md`에는 회전이 큰 본을 최대 5개 요약한다. 포즈 수치는 사용자의 의도 참고용이며 그대로 따르지 않는다. `poseInstructions`는 원본에서 고친 본의 부모 공간 로컬 이동·회전 차이이며, 루트는 컴포넌트 공간을 쓴다. 나열된 본은 사용자가 미리보기에서 직접 움직여 수정 기록이 있는 본이다. 수정 기록이 없는 VB·후처리·압축 차이는 지시에 넣지 않는다. 루트는 직접 움직였을 때만 들어가며 루트 모션 모드에 따른 잠금 차이는 제외한다. 나열되지 않은 본은 로컬 변환을 유지한다. 따라서 자식은 FK로 따라 움직이고, 자식 전체에 부모의 차이를 중복 적용하지 않는다.

손이 무기를 잡는 등 월드 위치를 유지해야 하는 관계는 이 지시만으로 자동 보존되지 않는다. 사용자 텍스트·다른 본 지시를 함께 확인하고 필요한 보정을 판단한다. 목표 포즈 앞뒤 프레임을 어떻게 연결할지는 작업 AI가 판단한다. 시트·뷰포트의 표시 색은 해석 보조이며 포즈 지시 데이터와 구분한다.

포즈 지시 저장은 미리보기 본 수정을 자동으로 지우지 않는다. 사용자는 주석 작성 영역의 **본 수정 초기화**로 지우고 Ctrl+Z로 복원할 수 있다. 이 동작은 AnimSequence 저장이나 키 작성이 아니다.
