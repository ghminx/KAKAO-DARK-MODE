# WindowShade — Windows 카카오톡 개인용 다크 표시 유틸리티 설계서

- 문서 버전: 0.2
- 작성 기준일: 2026-11-14
- 프로젝트명: `WindowShade` — 개인 개발용 가칭이며 카카오 공식 제품과 무관함
- 대상: Windows PC의 카카오톡 화면을 원본 변경 없이 어둡게 표시하는 로컬 유틸리티
- 사용 범위: 본인 PC에서의 개인 사용, 공개 배포·판매 제외
- 문서 상태: **합성 Fixture 전용 C++ PoC와 메모리 실측을 추가함. 실제 카카오톡의 구현·성능·호환성 검증은 미수행임**
- 근거 표기: `[R번호]`는 17절의 공식 기술 문서를 의미함. 기능 우선순위·성능 목표·구현 단계는 본 프로젝트의 설계 결정임

## 1. 목표와 핵심 결정

### 1.1 사용자 요구

Windows 카카오톡의 친구 목록·채팅 목록·설정창 등 밝은 영역을 어둡게 표시하는 것이 목표임. 카카오톡 내부의 채팅방 배경 변경 기능만으로 해결되지 않는 영역을 우선 대상으로 함.

카카오톡 원본 실행 파일, 설치 폴더, 프로세스 메모리, 통신, 인증 및 메시지 데이터베이스를 변경하지 않는 방식으로 개발함. 별도 유틸리티에서 화면을 캡처하고 색상을 변환한 뒤, 원래 창과 같은 위치에 결과를 표시하는 구조를 채택함.

### 1.2 제품의 정확한 성격

**카카오톡의 실제 테마를 교체하는 프로그램이 아니라, 사용자에게 보이는 화면을 변환하는 프로그램임.** 카카오톡 자체는 기존 화면을 계속 렌더링하며, 유틸리티가 그 위에 변환 결과를 표시함.

별도 복제창으로 카카오톡을 다시 구현하지 않음. 키보드·마우스 입력도 복제창에서 받아 재전송하지 않고, 원래 카카오톡 창으로 통과시키는 것을 기본 원칙으로 함.

### 1.3 우선순위

`입력 정상성·원본 보존 > 즉시 해제·개인정보 보호 > 창 정렬·팝업 가시성 > 필수 가독성 > 메모리 최소화 > 시각적 부가 개선·부가 기능` 순서로 적용함. 필수 동작을 유지하면서 메모리 사용량을 가장 중요한 자원 최적화 기준으로 적용함.

다크 화면이 잘 보이더라도 클릭·한글 입력·팝업 표시가 깨지는 경우 실사용 성공으로 판정하지 않음.

### 1.4 1차 범위

**활성화된 카카오톡 메인 친구·채팅 목록창 1개**를 최소 기능 제품(MVP)의 대상으로 설정함. 이미 어두운 배경을 적용한 개별 채팅방은 기본 제외함.

설정창·개별 대화창·동시 다중 창은 후속 단계로 구분함. 최초에는 카카오톡이 비활성화되거나 다른 창과 겹치는 경우 오버레이를 숨기는 보수적인 동작을 허용함.

## 2. 확인된 기술 기반과 아직 검증할 가정

| 구분 | 내용 | 근거 또는 처리 |
|---|---|---|
| 공식 API 기능 | Windows Graphics Capture를 통한 창 단위 화면 캡처 가능 | [R1], [R2] |
| 공식 API 기능 | layered window와 `WS_EX_TRANSPARENT` 조합의 하위 창 마우스 이벤트 통과 동작 | [R3] |
| 공식 API 제약 | `HTTRANSPARENT` 반환만으로 다른 프로세스의 창까지 입력 통과가 보장되지 않음 | 같은 스레드 조건에 관한 [R4] 참조 |
| 공식 API 제약 | DirectComposition의 `CreateTargetForHwnd` 대상은 호출 프로세스 소유 창이어야 함 | 카카오톡 HWND가 아닌 자체 overlay HWND에 연결함 [R5] |
| 공식 API 기능 | `WINEVENT_OUTOFCONTEXT` 방식의 창 이벤트 수신 가능 | 자체 프로세스에서 처리함 [R6] |
| 공식 API 제약 | 캡처 제외 플래그는 자체 창에만 적용 가능하며 절대적인 보안 보장 수단이 아님 | [R7] |
| 설계 가정 | 선택한 카카오톡 창이 가려진 상태에서도 필요한 프레임을 안정적으로 제공함 | 실제 카카오톡 버전에서 PoC 검증 필요함 |
| 설계 가정 | GPU 합성 오버레이와 입력 통과를 동시에 만족함 | 캡처와 별개의 핵심 PoC로 검증함 |
| 설계 가정 | 한글 입력 후보창·팝업을 가리지 않고 표시 순서를 유지함 | 실패 시 자동 숨김 정책 적용함 |
| 설계 가정 | 영상 픽셀만으로 UI와 이미지를 충분히 구분함 | 보장 불가함. 수동 제외 영역과 적용 범위 제한을 기본 수단으로 사용함 |

공식 문서가 개별 API의 존재를 입증하더라도 이 API들의 조합이 현재 카카오톡에서 완성형 다크모드로 동작함을 입증하는 것은 아님.

## 3. 기능 요구사항

### 3.1 필수 기능 — P0

| ID | 요구사항 | 완료 기준 |
|---|---|---|
| FR-01 | 사용자가 대상 창을 직접 선택함 | 다른 프로그램·로그인창·전체 화면을 자동 캡처하지 않음 |
| FR-02 | 대상 창의 밝은 UI를 다크 표시함 | 배경과 글자의 구분 가능, 선택·검색 상태의 식별 가능 |
| FR-03 | 클릭·더블클릭·휠·드래그 입력을 원래 창으로 통과시킴 | 입력 가로채기·복제 전송 없이 원래 기능 유지함 |
| FR-04 | 한글 입력·조합·붙여넣기를 유지함 | 입력 누락·중복·조합 해제·포커스 탈취 없음 |
| FR-05 | 이동·크기 변경·최소화·복원 상태를 추적함 | 정렬이 틀어진 프레임을 표시하지 않음 |
| FR-06 | 다른 앱·팝업·IME 후보창을 가리지 않음 | 순서 판단이 불확실하면 오버레이를 숨김 |
| FR-07 | 긴급 해제 기능 제공함 | 단축키 및 트레이에서 원래 화면 즉시 노출함 |
| FR-08 | 원본 보호 및 로컬 처리 유지함 | 설치 파일·데이터베이스·메모리·통신 변경 없음 |
| FR-09 | 캡처·GPU·대상 창 오류 시 안전하게 중지함 | 멈춘 화면을 덮어둔 채 입력을 계속 받지 않음 |
| FR-10 | 4K 모니터와 혼합 DPI 환경에서 정렬을 검증함 | 배율 변경 후 클릭 위치와 표시 위치의 일치 확인함 |
| FR-11 | 적용 제외 영역 및 원본 보기 기능 제공함 | 사진·아바타 등 오변환 영역을 사용자가 제외할 수 있음 |
| FR-12 | 실제 카카오톡 대신 합성 시험 창으로 초기 개발함 | 테스트 중 실제 메시지 자동 발송·실제 대화 저장 없음 |

### 3.2 후속 기능 — P1

설정 UI, 다크 강도 조절, 적용 프로필 저장, 특정 설정창에 대한 개별 적용, 수동 제외 영역 편집, 프레임 제한, 오류 상태 표시, 원격접속 환경 검증을 포함함.

기본 다크 프리셋은 `Soft Dark`와 `Deep Dark` 두 개로 제한함. 색상값은 초기 제안이며 실제 가독성 검증 후 확정함.

| 프리셋 | 배경 예시 | 글자 예시 | 용도 |
|---|---|---|---|
| Soft Dark | `#202124` | `#E8EAED` | 기본 사용 및 가독성 우선 |
| Deep Dark | `#151515` | `#DDDDDD` | 더 낮은 화면 밝기 선호 |

### 3.3 선택 기능 — P2

동시에 여러 카카오톡 창 적용, 안정적인 UI 영역 자동 인식, 고급 사진 보존, 자동 실행, 사용자 정의 프리셋, HDR 전용 처리, ARM64 지원을 후속 검토 대상으로 둠.

P2 기능이 P0 입력 안정성 확보를 지연하지 않도록 함.

### 3.4 개발하지 않는 기능

카카오톡 메시지 송수신 구현, 계정 로그인 대체, 대화 수집·검색·저장, OCR, 메시지 자동화, 통신 프로토콜 분석, DLL 주입, 실행 파일 패치, 보안 기능 우회, 광고 제거, 서버·웹 대시보드·동기화 기능을 제외함.

## 4. 개발 언어 및 기술 선정

### 4.1 권장 기술 구성

| 계층 | 선정 기술 | 책임 |
|---|---|---|
| 설정·트레이·프로필 | **C++20 / Win32 기본 컨트롤** | 설정 UI, 상태 표시, 프로필 파일, 사용자 제어 |
| Windows 그래픽 엔진 | **C++20 / C++/WinRT** | 캡처, Win32 창, 창 이벤트, GPU 자원 수명 관리 |
| 화면 캡처 | **Windows.Graphics.Capture** | 사용자가 선택한 HWND의 프레임 획득 |
| 색상 변환 | **Direct3D 11 + HLSL** | GPU 기반 텍스처 변환 및 마스킹 |
| 오버레이 합성 | **DirectComposition + 자체 Win32 HWND** | 변환 결과를 별도 창에 표시 |
| 창 상태 관찰 | **Win32 + Out-of-context WinEvents** | 위치·포커스·표시 상태·종료 감지 |
| 설정 저장 | **로컬 설정 파일** | 11절의 JSON은 계약 예시이며 파일 형식은 설정 구현 시 확정함 |
| 빌드 | **MSVC + Windows SDK + CMake** | C++ 실행 파일과 HLSL의 재현 가능한 빌드 |
| 시험 | **자체 UI 시험 창 + 측정 로그 + 필요한 순수 로직 시험** | 교차 프로세스 입력, 캡처·오버레이와 자원 검증 |

C++ 단독 실행 파일을 기본 산출물로 사용함. .NET·WPF·WebView·Electron·Qt를 기본 의존성으로 추가하지 않음. C++/WinRT는 Windows SDK의 헤더 기반 projection을 사용함. [R8]

### 4.2 C++ 단독을 선택한 이유

C++에서 Win32·WinRT·Direct3D를 직접 사용하고 설정창도 기본 Win32 컨트롤로 구현함. 관리 런타임과 P/Invoke 경계를 제거하고 동일 프로세스에서 자원 수명을 관리함. Rust보다 메모리가 적다는 측정 결과에 근거한 선택은 아니며, Windows API 연동의 단순성과 현재 빌드 환경을 고려한 결정임.

핵심 PoC가 통과하기 전에는 제품용 설정 UI를 만들지 않음. 시험용 제어창과 별도 Fixture만 사용함. 셰이더는 빌드 시 컴파일하여 실행 중 컴파일러 로드를 피함.

Python·Vite·FastAPI·Electron을 기본 기술로 선택하지 않음. 구현 불가능하다는 의미가 아니라, 이번 목표가 웹 서비스가 아닌 Windows 창·GPU 처리이므로 불필요한 런타임과 연동 계층을 줄이기 위한 결정임.

### 4.3 메모리 최소화 원칙

제품은 자체 엔진 DLL 없이 실행 파일 하나로 구성함. 초기 시험용 Fixture는 개인정보가 없는 별도 실행 파일이며 제품 상주 메모리 합계와 구분함. Windows·그래픽 드라이버·VC Runtime의 시스템 DLL은 사용함.

전체 화면 대신 선택 창 하나만 캡처함. GPU에서 변환하고 CPU readback·프레임별 이미지 인코딩·프레임 보관 큐를 사용하지 않음. 현재 PoC는 캡처 1개·작업 텍스처 1개·출력 버퍼 2개를 사용하며 3개 크기와 100회 초기화·해제를 검증함. 버퍼 1개가 모든 환경에서 안정적이거나 2개보다 항상 메모리가 적다는 보장은 아님. 명시적 해제 시 캡처·D3D 자원을 해제함. 작업 집합을 강제로 비워 수치만 낮추는 조작을 사용하지 않음.

## 5. 실행 구조

```text
카카오톡 원본 창
  ├─ 원래 키보드·마우스 입력 처리
  └─ Windows Graphics Capture로 화면 프레임 제공
                 │
                 ▼
        자체 D3D11 GPU 텍스처
                 │
                 ▼
   HLSL 색상 변환 + 적용/제외 마스크
                 │
                 ▼
   자체 입력 통과 오버레이 HWND
   └─ 원래 카카오톡 창의 위치에 맞춰 표시

C++ Win32 설정/트레이 → 동일 실행 파일의 엔진 제어
WinEvents 관찰 → 창 정렬·가림·중지 판단
```

카카오톡 창을 `SetParent`로 자체 창 아래에 편입하지 않음. 카카오톡의 윈도 프로시저, 스타일, owner, 레지스트리, 파일을 수정하지 않음.

DirectComposition은 자체 overlay HWND에만 연결함. 다른 프로세스 소유 HWND에 직접 합성 대상을 생성할 수 없다는 공식 제약을 준수함. [R5]

## 6. 캡처 및 GPU 처리 설계

### 6.1 대상 선택

최초 실행 시 캡처 기능을 비활성화함. 사용자가 목록 또는 창 선택 UI에서 카카오톡 메인 창을 선택하고 적용함.

선택한 HWND의 PID·실행 경로·프로세스 시작 시점·창 생존 여부를 검증함. 창 제목만으로 대상을 확정하지 않음. 제목·대화 상대 이름은 디스크에 기록하지 않음.

`IGraphicsCaptureItemInterop::CreateForWindow`는 HWND 기반 창 캡처 항목을 만드는 공식 API임. 사용자의 명시적 선택 후 사용하는 방식을 기본안으로 함. [R2]

### 6.2 프레임 흐름

WGC 프레임 수신 후 유효 영역을 자체 GPU 텍스처에 복사하고, 색상 변환 셰이더를 거쳐 composition surface에 표시함. CPU의 `Bitmap`·PNG·JPEG 변환을 매 프레임 수행하지 않음.

캡처 프레임을 반납한 뒤 해당 surface를 계속 참조하지 않음. 캡처 크기와 `ContentSize`가 다를 수 있으므로 유효 영역과 프레임 풀 재생성 조건을 처리함. [R1]

현재 PoC에서는 크기 변경 시 캡처·장치·출력 자원을 함께 재생성함. 단순 버퍼 resize 후 대형 GPU 할당이 유지되는 현상을 실제 시험에서 관측했기 때문임. 재생성 중 원본 화면 노출과 추가 지연을 허용하며 세부 결과는 `docs/POC_RESULTS.md`에 기록함.

`CreateFreeThreaded`를 사용하고 UI 스레드에서 최신 프레임을 가져오는 최소 경로부터 검증함. 자체 렌더 스레드와 프레임 큐는 측정 근거 없이 추가하지 않음. 캡처 풀 수명을 관리하며 오래된 프레임을 쌓지 않음. [R13]

### 6.3 렌더링 정책

기본 갱신 상한은 30FPS로 제안함. 60FPS는 후속 측정 후 선택 기능으로 제공함. 최신 프레임 우선 정책으로 큐 길이를 제한함.

정지 화면에는 반복 색상 변환을 최소화함. 다만 화면 변화가 없어 새 프레임이 오지 않는 현상을 엔진 장애로 오판하지 않음. 프레임 미도착과 제어 스레드의 heartbeat 장애를 구분함.

기본 대상은 SDR임. HDR 환경에서 BGRA8만 고정 사용하는 경우 색상 문제가 발생할 수 있으므로 HDR을 감지하면 미지원 안내 또는 적용 중지를 우선함. HDR 처리 구현은 별도 단계로 분리함. [R1]

커서가 두 번 표시되지 않도록 캡처 세션의 커서 포함 여부를 확인함. 지원 환경에서는 `IsCursorCaptureEnabled=false`를 검토하고 시스템 커서는 그대로 유지함. [R14]

### 6.4 자기 캡처 및 화면 공유

전체 모니터가 아니라 선택 창만 캡처하는 구조를 기본으로 함. 별도 오버레이가 캡처 결과에 다시 포함되는지 실제 조합에서 검사함. 반복 반전·잔상 등 재귀 징후가 확인되면 즉시 적용을 중지함.

`WDA_EXCLUDEFROMCAPTURE`는 기본 비활성화함. 사용자가 Chrome 원격 데스크톱을 사용하므로, 오버레이를 캡처에서 제외하면 원격 화면에는 변환 전 화면이 보일 가능성이 있기 때문임. 이는 사용 중인 원격 캡처 경로에 따라 별도 검증이 필요한 사항임.

해당 플래그가 꼭 필요한 경우 자체 overlay HWND에만 선택적으로 적용함. 카카오톡 창의 캡처 정책을 변경하거나 보호된 화면을 우회하지 않음. 이 API는 절대적인 개인정보 보호 기능으로 홍보하지 않음. [R7]

## 7. 입력·창 관리 설계

### 7.1 입력 통과

자체 overlay에 `WS_EX_LAYERED`, `WS_EX_TRANSPARENT`, `WS_EX_NOACTIVATE`, `WS_EX_TOOLWINDOW` 조합을 검증함. layered window의 마우스 통과 동작과 비활성 창의 동작은 공식 문서에 근거하되, GPU 합성과 결합한 상태는 PoC 통과가 필요함. [R3], [R10]

`WM_NCHITTEST`에서 `HTTRANSPARENT`만 반환하면 다른 프로세스까지 모든 입력이 통과한다고 가정하지 않음. 해당 값의 설명에는 같은 스레드 범위에 대한 제약이 존재함. [R4]

`SendInput`, 키보드 후킹, 메시지 복제, IME 재구현을 정상 경로로 사용하지 않음. 입력 통과가 실패한 경우 이를 우회하기 위해 입력 중계 기능을 자동 도입하지 않음.

### 7.2 위치·배율

화면 좌표, 클라이언트 좌표, 캡처 텍스처 좌표를 구분함. 엔진의 정렬 기준은 물리 픽셀로 통일함.

Per-Monitor V2 DPI awareness를 적용하고 100%·125%·150%·200% 배율을 시험함. 음수 좌표가 존재하는 다중 모니터 배치도 포함함. 배율 변경 시 위치·크기·마스크·캡처 버퍼를 다시 계산함. [R11]

창 그림자·보이지 않는 리사이즈 테두리·둥근 모서리와 실제 캡처 영역의 차이를 시험 창으로 보정함. `GetWindowRect` 하나의 결과가 항상 캡처 이미지와 동일하다고 가정하지 않음.

### 7.3 창의 앞뒤 순서

항상 모든 앱 위에 남는 최상위 창으로 구현하지 않음. MVP는 선택한 대상이 활성화된 경우에만 표시하고, 대상 바로 위의 적절한 순서를 유지하도록 설계함.

다른 앱이나 별도 popup이 대상 위를 덮으면 전체 오버레이를 숨기는 보수적인 정책을 기본으로 함. IME 후보창은 카카오톡과 다른 프로세스일 수 있으므로 같은 PID의 창만 확인하는 방식으로 끝내지 않음.

정렬·가림 여부를 확신할 수 없는 경우 원래 화면을 표시함. 원래 화면으로 돌아가는 현상은 MVP의 허용된 제한으로 문서화하되, 이를 완벽한 다크테마라고 표현하지 않음.

### 7.4 이벤트와 상태 전환

`SetWinEventHook(..., WINEVENT_OUTOFCONTEXT, ...)` 기반 이벤트 관찰을 사용함. DLL을 대상 프로세스로 넣는 in-context hook을 사용하지 않음. [R6]

```text
Disabled → Selecting → Preview → Active
                              ├→ Suspended → Active
                              ├→ Faulted → Disabled
                              └→ Disabled
```

- `Disabled`: 캡처·오버레이 비활성 상태임
- `Selecting`: 사용자 대상 선택 상태임
- `Preview`: 별도 미리보기에서 색상과 캡처를 확인하는 상태임
- `Active`: 입력 통과가 검증된 오버레이 표시 상태임
- `Suspended`: 최소화·비활성화·가림·크기 변경 등으로 표시를 중단한 상태임
- `Faulted`: 오류를 표시하고 원래 화면을 노출한 상태임

이동·크기 변경 도중에는 오버레이를 숨길 수 있음. 새 크기의 유효 프레임이 준비된 뒤 재표시함. 대상 종료·화면 잠금·세션 변경·캡처 실패 시에는 마지막 프레임을 계속 노출하지 않음.

### 7.5 긴급 해제

기본 제안 단축키는 `Ctrl+Alt+Shift+D`이며 변경 가능하도록 함. `RegisterHotKey` 등록 실패와 다른 앱 단축키 충돌을 처리함. F12 등 예약 키를 강제 사용하지 않음. [R12]

긴급 해제 시 GPU 작업 완료를 기다리지 않고 자체 overlay를 먼저 숨김. 이후 캡처·GPU 자원을 정리함. UI 또는 native 엔진 전체가 멈춘 경우에는 작업 관리자에서 WindowShade를 종료하여 자체 창을 제거할 수 있어야 함.

## 8. 색상 변환과 이미지 보존

### 8.1 접근 방식

단순한 검정 반투명 막은 글자까지 어둡게 하므로 최종 구현으로 채택하지 않음. 전체 RGB 반전은 사진·이모티콘·상태색까지 바뀌므로 진단용 프리셋으로만 사용함.

권장 기본안은 **명시적 적용 영역 + 제외 영역 + 저채도 중심 명도 변환**임. 흰 배경과 어두운 글자를 서로 구분 가능하도록 조정하고, 채도가 높은 UI 색상은 가능한 한 유지함.

이 방법은 휴리스틱이며 실제 UI의 의미를 이해하는 알고리즘이 아님. 흑백 사진·저채도 이미지·이미 어두운 영역은 오변환 가능성이 있음.

### 8.2 마스크 우선순위

`사용자 제외 영역 > 명시적 적용 영역 > 나머지 원본 유지` 순서로 처리함.

MVP에서는 메인 목록의 프로필 사진 열 전체를 제외하는 방식도 허용함. 사진 주변 일부가 밝게 남는 것보다 사진의 색상을 잘못 바꾸지 않는 것을 우선함.

수동 마스크는 기준 클라이언트 영역 대비 정규화 좌표로 저장함. 창 비율·UI 배율·카카오톡 버전이 달라지면 자동 유효성을 보장하지 않음. 허용 범위를 벗어난 경우 적용 중지 후 재설정을 요청함.

### 8.3 픽셀 처리 계약

```text
출력 = 원본 × (1 - 적용량) + 변환색 × 적용량
적용량 = 적용마스크 × (1 - 제외마스크) × 사용자강도
```

마스크·입력·출력은 동일한 물리 픽셀 기준으로 계산함. SDR sRGB 입력의 gamma 처리, GPU surface의 UNORM/sRGB 구분, 알파 premultiplication 여부를 명시하고 이중 변환을 방지함.

경계의 글자 안티앨리어싱·회색 글자·선택 강조색·읽지 않은 메시지 배지·검색 하이라이트를 별도로 검증함. 색을 보존한 배지가 새 배경에서 읽기 어려워지는 경우도 실패로 판정함.

### 8.4 UI Automation의 위치

UI Automation은 선택적인 구조·경계 정보 조사 수단으로만 사용함. 다른 앱의 배경색을 보편적으로 바꾸는 API로 취급하지 않음. 실제로 얻을 수 있는 정보는 대상 앱의 provider 구현에 따라 달라짐. [R15]

MVP는 UI Automation에 의존하지 않음. 후속 적용 시에도 `TextPattern`, 메시지 문자열, 이름·내용 수집을 기본 기능으로 추가하지 않음.

## 9. 개인정보·권한·원본 보호

### 9.1 금지 조건

카카오톡 설치 폴더 쓰기, 리소스·EXE·DLL 교체, `ReadProcessMemory`/`WriteProcessMemory`를 통한 대상 메모리 접근, remote thread 생성, DLL injection, 내부 함수 hook, 대화 DB 읽기, 인증 토큰 접근, 네트워크 가로채기, 프록시 삽입, 카카오톡 창 subclassing을 금지함.

관리자 권한, Windows 서비스, 드라이버, `uiAccess=true`, 백신 예외 등록을 기본 요건으로 만들지 않음. 보안 정책 또는 캡처 제한이 적용된 환경에서는 제한을 우회하지 않음.

### 9.2 처리되는 정보의 정확한 범위

화면을 변환하므로 **사용자에게 보이는 메시지·프로필 사진이 픽셀 형태로 메모리/GPU에 들어올 수 있음**. 따라서 메시지 정보에 전혀 접근하지 않는다는 표현을 사용하지 않음.

메시지 문자열 추출, 이미지 저장, 화면 녹화, 분석 서버 전송을 수행하지 않는 것이 설계 목표임. 기본 로그에는 오류 코드·버전·성능 수치·내부 상태만 기록함.

실제 대화 화면을 screenshot·crash dump·test fixture로 자동 저장하지 않음. 프로그램에서 full-memory dump를 생성하지 않으며, OS 자체 진단 수집까지 차단한다고 보장하지 않음.

### 9.3 약관과 외부 코드

본 문서는 개인용·비변조 구현 범위를 정한 기술 설계서이며, 특정 서비스 약관 또는 법적 적합성을 확정한 의견서가 아님.

기존 다크모드 프로젝트의 코드를 사용하려면 실제 LICENSE를 확인하고 해당 조건을 준수함. 공개 저장소라는 이유만으로 자유로운 복사·사용을 가정하지 않음. 카카오 로고·아이콘·원본 UI 리소스를 앱 자산으로 포함하지 않음.

## 10. 모듈 및 인터페이스

### 10.1 권장 폴더 구조

```text
WindowShade/
├─ PROJECT_SPEC.md
├─ README.md
├─ CMakeLists.txt
├─ src/
│  ├─ poc.cpp                  # 최소 캡처·변환·오버레이·메모리 측정
│  ├─ transform.hlsl           # GPU 색상 변환
│  └─ app.manifest             # 일반 권한·Per-Monitor V2
├─ tools/
│  └─ fixture.cpp              # 실제 개인정보가 없는 별도 시험 프로세스
├─ scripts/
│  ├─ build.ps1
│  ├─ test.ps1
│  └─ measure.ps1
└─ docs/
   ├─ ENVIRONMENT.md
   └─ POC_RESULTS.md
```

최소 PoC 구성을 기준으로 사용하고, 제품 구현 시 필요한 책임만 분리하는 방침임.

### 10.2 동일 실행 파일 내부 책임

다음은 구현할 API의 책임 계약이며, 완성된 SDK가 아님.

| 인터페이스 | 책임 |
|---|---|
| `CreateEngine` | 엔진·제어 스레드·오류 경로 생성 |
| `StartPreview` | 선택 HWND를 캡처하여 별도 미리보기에 표시 |
| `StartOverlay` | 통과된 검증 조건에서 자체 overlay 활성화 |
| `UpdateSettings` | 색상·마스크·프레임 제한 갱신 |
| `Suspend` / `Resume` | 창 상태에 따른 임시 중지·재개 |
| `Stop` | overlay 우선 숨김 후 캡처 해제 |
| `GetDiagnostics` | 콘텐츠를 제외한 상태·성능 수치 반환 |
| `DestroyEngine` | 이벤트·핫키·창·GPU 자원 해제 |

외부 C ABI·P/Invoke·별도 SDK를 만들지 않음. C++ RAII와 COM smart pointer로 자원 수명을 관리함. Win32 callback 경계에서 오류를 처리하고 오버레이를 먼저 숨긴 뒤 오류 코드를 기록함.

그래픽 엔진과 제어창이 같은 프로세스이므로 엔진 정지를 독립 프로세스처럼 격리한다고 표현하지 않음. overlay 종료·해제의 안전성을 우선 확보함.

## 11. 로컬 설정 예시

저장 위치는 `%LOCALAPPDATA%\WindowShade\settings.json`으로 제안함. 파일에는 대화 내용·스크린샷·계정 정보·API 키를 포함하지 않음.

```json
{
  "schemaVersion": 1,
  "enabled": false,
  "startup": {
    "runAtSignIn": false,
    "restoreCaptureAutomatically": false
  },
  "target": {
    "selectionRequired": true,
    "scope": "single-window",
    "allowChatWindows": false
  },
  "render": {
    "mode": "masked-neutral-remap",
    "preset": "soft-dark",
    "strength": 0.85,
    "maxFps": 30,
    "requireSdr": true,
    "captureCursor": false,
    "excludeOverlayFromCapture": false
  },
  "visibility": {
    "onlyWhenTargetForeground": true,
    "hideOnOverlap": true,
    "hideDuringMoveResize": true,
    "hideOnUnknownPopup": true
  },
  "hotkeys": {
    "disableOverlay": "Ctrl+Alt+Shift+D"
  },
  "privacy": {
    "saveFrames": false,
    "logWindowTitles": false,
    "telemetryEnabled": false
  },
  "profiles": []
}
```

위 스키마는 설계 예시이며 구현 후 migration 규칙을 확정함. `profiles`가 비어 있으면 임의의 전체 창 변환을 시작하지 않고 미리보기와 적용 영역 선택으로 진입함.

설정은 임시 파일 작성 후 교체 방식으로 저장함. 손상된 설정을 읽으면 안전한 기본값으로 복구하고 자동 캡처를 시작하지 않음.

## 12. 단계별 개발 계획과 통과 조건

### M0. 환경 조사·금지 조건 고정

Windows 빌드, 카카오톡 버전, GPU·드라이버, 모니터 해상도·배율·HDR, MSVC·Windows SDK 가용성을 조사함. 관리자 권한 없이 조사 가능한 범위만 사용함.

`docs/ENVIRONMENT.md`에 개인정보를 제외한 환경을 기록함. 현재 문서의 가정을 실제 사실로 바꾸지 않고, 확인되지 않은 항목은 `미확인`으로 표시함.

**통과 조건:** 실제 툴체인으로 최소 native 프로그램 빌드·실행 확인함. 도구 설치가 필요하면 목록을 보고하며 임의 관리자 설치를 수행하지 않음.

### M1. 별도 시험 창과 캡처 미리보기

텍스트 입력, 한글 조합, 스크롤 목록, 컬러/흑백 그림, 팝업, 체크박스를 포함한 자체 Fixture를 생성함. fixture는 overlay와 다른 프로세스로 실행함.

선택 창 캡처 → GPU 원본 표시 → 진단용 반전 → 마스크 변환 순서로 구현함. 이 단계에서 실제 카카오톡에는 덮어씌우지 않음.

**통과 조건:** 유효 프레임과 크기 변경을 처리하며 반복 초기화·종료에서 오류·뚜렷한 자원 누수 없음.

### M2. 외부 오버레이 실현성 검증 — 핵심 관문

GPU 표시와 입력 통과를 결합함. 별도 프로세스의 Fixture에서 마우스·키보드·한글·IME 후보창·팝업·다른 앱 겹침·긴급 해제를 시험함.

**통과 조건:** 입력 가로채기 없이 정상 동작하고, 다른 창을 가리지 않으며, 장면 정렬이 맞음. 렌더링만 성공한 경우 미통과임.

실패 시 `docs/POC_RESULTS.md`에 최소 재현 사례와 실패 API 조합을 기록함. 제품 설정 UI 제작·전체 카카오톡 적용으로 넘어가지 않음. 대안은 독립 미리보기 또는 제한적인 눈부심 완화로 분리하며, 원래 목표 달성으로 표시하지 않음.

### M3. 카카오톡 메인 창 적용

사용자가 선택한 메인 친구·채팅 목록창 1개에 적용함. 프로필 사진 열 제외, 다른 앱 활성화 시 숨김, popup 발생 시 숨김을 기본으로 함.

**통과 조건:** 실제 사용자가 주요 조작을 수동 시험하여 문제 없음 확인함. 시험 자동화가 실제 메시지를 보내지 않음.

### M4. Win32 앱·설정·프로필

동일 C++ 실행 파일에 Win32 기본 설정창, 트레이, 강도·프리셋 선택, 수동 제외 영역, 상태·오류 표시, 설정 저장을 구현함. 설정창은 필요할 때만 생성하고 닫으면 해제함.

**통과 조건:** 설정 재실행·복구, 단축키 충돌 처리, 비활성 상태 시작, 종료 시 원래 화면 복구 확인함.

### M5. 4K·장기 사용·원격접속 검증

4K 배율과 혼합 DPI, 반복 창 이동, 화면 잠금·절전 복귀, GPU reset/오류 경로, Chrome 원격 데스크톱 화면 표시를 검증함. 기본 시험은 로컬 PC 기준이며 원격 세션의 결과는 별도 표기함.

**통과 조건:** 14절 테스트 결과와 실제 측정치를 기록함. 미시험 항목을 지원된 기능으로 표기하지 않음.

### M6. 선택적 확장

설정창·개별 채팅창·다중 창을 하나씩 추가함. 안정적인 이미지 보존 또는 구조 인식은 별도 실험으로 진행함.

새 창 유형마다 M2 수준의 입력·가림·긴급 해제 시험을 반복함.

## 13. 성능 목표와 측정 규칙

아래 수치는 **초기 설계 목표이며 측정 결과 또는 보장값이 아님**. M0에서 기준 PC와 창 크기를 기록한 뒤 실측으로 조정함.

| 항목 | 초기 목표 | 측정 시 주의사항 |
|---|---|---|
| 갱신 | 기본 상한 30FPS, 60FPS 선택 검토 | 정지 화면에서 30FPS를 억지 유지하지 않음 |
| 프레임 지연 | 수신→표시 제출 p95 50ms 이하 목표 | 실제 모니터 발광·입력 전체 지연과 구분함 |
| 긴급 해제 | 정상 메시지 처리 상태에서 200ms 이내 숨김 목표 | 앱 전체 hang 상황과 구분함 |
| CPU | 기준 1600×1200 이하 창에서 정지 2%, 스크롤 8% 이하 목표 | 프로세스 CPU의 전체 시스템 기준·측정 구간 명시함 |
| RAM | 350MiB 고정 목표 폐기, 필수 동작을 유지하며 측정 기준선 최소화 | WorkingSetSize·PrivateUsage·peak를 MiB로 각각 기록함. 강제 working-set trimming 금지함 |
| GPU 메모리 | 프로세스 local/non-local 사용량과 텍스처 payload 추정치를 구분함 | QueryVideoMemoryInfo 실패는 미측정으로 표기함. DWM·다른 프로세스 비용은 별도임 |
| 반복 안정성 | 100회 적용/해제와 1시간 사용 시험 | 결과와 미수행 여부를 명시함 |

타이밍은 프레임 수신 시점·렌더 제출 시점 등 실제 측정 가능한 값으로 이름을 정함. 그래픽 API 호출 반환만으로 최종 화면 표시 완료를 단정하지 않음.

RAM과 GPU 수치는 중복·공유·드라이버 회계 차이가 있으므로 단순 합산하지 않음. 측정은 Release x64에서 비활성 기준선·미리보기·오버레이 정지/변화·해제 후 상태로 구분함. 캡처 크기·관찰 시간·sample 수·합성 Fixture 여부를 함께 기록함. 정지 화면의 낮은 FPS가 버퍼 메모리 감소를 의미한다고 가정하지 않음.

4K 모니터 사용과 3840×2160 전체 창 처리 부하를 구분함. 성능이 부족하면 캡처 대상 범위·프레임 상한을 조정하되, 글자가 흐려지는 무조건적인 다운스케일링을 기본 해법으로 사용하지 않음.

## 14. 테스트 및 수용 기준

| 시험 ID | 시험 | 통과 기준 |
|---|---|---|
| T01 | 원본 무변조 점검 | 유틸리티가 카카오톡 경로·설정·DB에 쓰기 수행하지 않음 |
| T02 | 선택 대상 격리 | 선택하지 않은 창·전체 화면을 캡처하지 않음 |
| T03 | 교차 프로세스 클릭 | Fixture의 클릭·더블클릭·휠·드래그 동작 유지함 |
| T04 | 한글 입력 | 조합·한영 전환·삭제·줄바꿈에서 누락·중복 없음 |
| T05 | IME·한자 후보창 | 후보창을 가리지 않거나 안전하게 overlay 숨김 |
| T06 | 팝업·대화상자 | 메뉴·파일 선택·알림을 가리지 않음 |
| T07 | 다른 앱 겹침 | 브라우저·시작 메뉴·작업 관리자 등을 overlay가 덮지 않음 |
| T08 | 위치 변경 | 이동·리사이즈 중 틀어진 위치 표시 없음 |
| T09 | 4K·DPI | 100/125/150/200% 및 혼합 DPI에서 표시·입력 위치 일치함 |
| T10 | 가독성 | 일반/회색 글자·배지·선택·검색 강조가 구분됨 |
| T11 | 사진 제외 | 지정 영역의 색상 변환 없음, 마스크 변경 시 안전한 재설정 |
| T12 | 자기 캡처 | 반복 색상 반전·잔상·자기 복제 없음 |
| T13 | 종료·오류 | 대상/유틸리티 종료 및 capture 오류 시 원본 즉시 노출함 |
| T14 | 긴급 해제 | 단축키·트레이 해제 정상 동작함 |
| T15 | 권한 | 일반 사용자 권한으로 실행, 권한 상승 요구 없음 |
| T16 | 정보 저장 | 실제 화면·창 제목·메시지가 로그나 파일에 남지 않음 |
| T17 | 반복·장기 | 100회 반복과 1시간 시험에서 증가성 자원 누수 없음 |
| T18 | 잠금·절전 | 잠금 시 마지막 화면 노출 중지, 복귀 후 상태 재검증함 |
| T19 | Chrome 원격 | 원격 화면에서 적용 여부를 실제 확인하고 차이를 문서화함 |
| T20 | HDR·미지원 | 잘못된 색상으로 강제 표시하지 않고 중지 또는 미지원 안내함 |

결과는 `PASS / FAIL / NOT RUN / NOT SUPPORTED`로 관리함. 카카오톡 실제 입력 테스트는 사용자가 수동 수행하며, 자동 시험은 합성 Fixture에 한정함.

## 15. 빌드·배포·유지보수

실행 대상은 우선 Windows 11 x64로 설정함. Windows 10·ARM64 지원 여부는 별도 검증 없이 표기하지 않음.

툴체인은 빌드 스크립트와 환경 문서에 기록함. Windows SDK 10.0.22621.0을 초기 기준으로 사용함. 외부 의존성을 도입하면 버전·라이선스를 기록함.

개인 실행용 portable 폴더를 기본 산출물로 함. 실행 시 관리자 권한을 요구하지 않으며 자동 서비스 설치·시작프로그램 등록·네트워크 업데이트를 수행하지 않음. VC Runtime의 배포 방식은 제품 패키징 시 확정함.

기본 앱 manifest는 `asInvoker`, `uiAccess=false`로 구성함. 자체 엔진 DLL과 관리 런타임을 사용하지 않음.

카카오톡 업데이트 후 UI 위치가 달라지면 기존 마스크를 무조건 재사용하지 않음. 프로필을 비활성화하고 재검증 가능한 상태로 전환함.

## 16. Codex 구현 원칙 및 첫 작업

프로젝트 루트의 실제 지침과 `PROJECT_SPEC.md`, `README.md`, `docs/POC_RESULTS.md`를 확인하고 시작함. 존재하지 않는 파일을 읽은 것으로 처리하지 않음.

첫 작업은 전체 제품 구현이 아니라 **M0~M1의 환경 확인, 별도 시험 창, 캡처 미리보기 구축**임. 이후 M2의 입력 통과와 가림 문제를 통과한 뒤 카카오톡에 적용함.

각 단계 종료 시 변경 파일, 실행한 명령, 테스트 결과, 미검증 항목, 다음 단계의 진입 조건을 보고함. 사용자의 Windows GUI를 실제로 시험하지 못한 경우 그 사실을 명시함.

합격 조건을 만족하지 못한 경우 캡처 실패를 성공처럼 처리하거나, 금지한 injection·입력 중계·전체 화면 캡처로 조용히 대체하지 않음.

## 17. 공식 참고 자료

2026-11-14에 확인한 공개 1차 자료임. API 기능·제약의 근거이며 현재 카카오톡에서의 실사용 검증을 대체하지 않음.

| 번호 | 자료 | 주소 |
|---|---|---|
| R1 | Microsoft Learn — Screen capture | `https://learn.microsoft.com/en-us/windows/apps/develop/media-authoring-processing/screen-capture` |
| R2 | Microsoft Learn — IGraphicsCaptureItemInterop::CreateForWindow | `https://learn.microsoft.com/en-us/windows/win32/api/windows.graphics.capture.interop/nf-windows-graphics-capture-interop-igraphicscaptureiteminterop-createforwindow` |
| R3 | Microsoft Learn — Window Features / Layered Windows | `https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features` |
| R4 | Microsoft Learn — WM_NCHITTEST | `https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-nchittest` |
| R5 | Microsoft Learn — IDCompositionDevice::CreateTargetForHwnd | `https://learn.microsoft.com/en-us/windows/win32/api/dcomp/nf-dcomp-idcompositiondevice-createtargetforhwnd` |
| R6 | Microsoft Learn — SetWinEventHook | `https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwineventhook` |
| R7 | Microsoft Learn — SetWindowDisplayAffinity | `https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowdisplayaffinity` |
| R8 | Microsoft Learn — Introduction to C++/WinRT | `https://learn.microsoft.com/en-us/windows/apps/develop/cpp-winrt/intro-to-using-cpp-with-winrt` |
| R9 | Microsoft Learn — QueryVideoMemoryInfo | `https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_4/nf-dxgi1_4-idxgiadapter3-queryvideomemoryinfo` |
| R10 | Microsoft Learn — Extended Window Styles | `https://learn.microsoft.com/en-us/windows/win32/winmsg/extended-window-styles` |
| R11 | Microsoft Learn — High DPI Desktop Application Development | `https://learn.microsoft.com/en-us/windows/win32/hidpi/high-dpi-desktop-application-development-on-windows` |
| R12 | Microsoft Learn — RegisterHotKey | `https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-registerhotkey` |
| R13 | Microsoft Learn — Direct3D11CaptureFramePool / CreateFreeThreaded | `https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.direct3d11captureframepool?view=winrt-26100` |
| R14 | Microsoft Learn — GraphicsCaptureSession / IsCursorCaptureEnabled | `https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.graphicscapturesession?view=winrt-26100` |
| R15 | Microsoft Learn — UI Automation Providers Overview | `https://learn.microsoft.com/en-us/windows/win32/winauto/uiauto-providersoverview` |
