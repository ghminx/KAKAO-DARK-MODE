# KAKAO-DARK-MODE

Windows 카카오톡 메인 목록창을 원본 변경 없이 어둡게 표시하는 개인용 `WindowShade` 실험 버전임. C++20 / Win32 / C++/WinRT / D3D11 / DirectComposition만 사용함.

- .NET·WPF·브라우저 UI·자체 엔진 DLL을 사용하지 않음
- 캡처 1개·작업 텍스처 1개·출력 버퍼 2개를 사용함
- 메시지 송수신·입력 중계·카카오톡 파일·DB·메모리 변경을 수행하지 않음
- 화면 픽셀은 GPU/메모리에서 처리하며 메시지·창 제목·화면 이미지를 로그에 저장하지 않음
- 카카오 및 카카오톡의 공식 제품과 무관함

## 카카오톡 적용

`build\Release\WindowShade.exe`를 실행함. 시작 상태는 캡처 비활성임.

1. 카카오톡에 로그인하고 친구·채팅 목록 메인 창을 열어 둠
2. WindowShade의 **새로고침** 후 메인 후보를 선택함. 표시되는 실행 경로 확인 필요함
3. **로그인된 친구·채팅 목록 메인 창임을 확인** 항목을 선택함
4. **미리보기**를 누른 뒤 **변환 영역 선택**으로 미리보기 이미지를 드래그함
5. **보호 영역 선택**으로 사진·아바타 영역을 지정함. 초기값은 왼쪽 30% 전체 보호임
6. 원본 색상 보존과 가독성을 확인한 뒤 **적용**함
7. **해제** 또는 **Ctrl+Alt+Shift+D**로 오버레이를 먼저 숨기고 캡처·GPU 자원을 해제함

초록 테두리는 변환 영역, 주황 테두리는 보호 영역임. 보호 영역은 변환 영역보다 우선함. 변환 영역을 지정하지 않으면 적용되지 않음. 현재 각 영역은 직사각형 1개씩 지원하며 사진 자동 인식 기능은 없음.

다른 앱·메뉴·팝업이 겹치면 오버레이를 숨김. 카카오톡 창 크기·배율·모니터가 바뀌면 적용을 해제하고 영역 재선택을 요구함. 현재 카카오톡 UI 상태를 완전히 자동 판별하지 못하므로 로그인창·대화창에 적용하지 않도록 메인 창 확인이 필요함.

**합성 창의 Windows IME API 조합·확정과 팝업 정책을 확인한 실험 버전임. 실제 카카오톡의 물리 키 입력·한자 후보창·장기 사용 호환성을 모두 검증한 완성 제품은 아님.** 최신 결과는 [2단계 검증 결과](docs/STAGE2_RESULTS.md)에 기록함.

## 빌드

Windows x64, Visual Studio 2022 C++ Build Tools, Windows SDK **10.0.22621.0** 필요함. SDK의 C++/WinRT와 FXC를 사용하며 외부 패키지를 내려받지 않음.

```powershell
.\scripts\build.ps1
```

주 실행 파일은 `build\Release\WindowShade.exe`임. 별도 시험 도구로 `WindowShade.Fixture.exe`, `WindowShade.InputCheck.exe`가 생성됨. 제품 실행에는 시험 도구가 필요하지 않으며 시스템 VC Runtime DLL은 필요함. 이전 `WindowShade.Poc.exe` 이름은 초기 기록에만 사용함.

## 직접 입력 없는 자동 시험

```powershell
.\scripts\test-input.ps1 -ImeOnly
.\build\Release\WindowShade.InputCheck.exe --selector-check
.\build\Release\WindowShade.InputCheck.exe --mask-check
.\scripts\test.ps1 -Scenario Sizes
.\scripts\test.ps1 -Scenario Cycles
```

- `ImeOnly`: 별도 합성 창의 실제 Windows IME로 조합·확정을 수행하고 이벤트·문자열·진행 중 조합 상태를 검증함. 키보드 입력을 전송하지 않음
- `selector-check`: 비활성 시작·자동 대상 미선택·미선택 적용 차단과 정규화 좌표 계약을 검증함. 실제 카카오톡 화면을 캡처하지 않음
- `mask-check`: 합성 창과 자체 미리보기의 메시지 처리로 영역 미선택 차단·드래그 선택·컨트롤 가림 방지를 검증함. 전역 포인터를 움직이지 않음
- `Sizes`: 약 80초 동안 뒤쪽의 합성 창을 640×720 → 1600×1200 → 3840×2160 → 640×720으로 변경하여 캡처·렌더·메모리를 측정함
- `Cycles`: 유효 프레임을 받은 뒤 캡처·GPU를 해제하는 과정을 100회 반복함

## 오버레이 아래의 IME·팝업 시험

```powershell
.\scripts\test-input.ps1 -WaitForFocus
```

합성 Fixture에서 IME 조합·확정, 포커스 유지, 비활성 팝업, 다른 프로세스 팝업, native 메뉴, 해제를 확인함. 실제 키보드 타이핑이나 실제 카카오톡 조작을 수행하지 않음. Windows가 전경 전환을 거부하면 최대 60초 동안 Fixture 입력칸의 사용자 클릭을 기다림. 활성화되지 않으면 `NOT RUN`으로 종료함.

한자 후보창은 Microsoft IME API로 실제 생성을 시도하며 확인 근거가 없으면 `NOT_SUPPORTED`로 구분함. WGC와 IME는 로그인된 Windows 그래픽 세션이 필요함. 시험 전에 다른 WindowShade를 종료해 전역 단축키 충돌을 피할 필요가 있음.

Playwright는 브라우저 대상 도구이므로 자체 native 자동 시험을 사용함. [Playwright 공식 문서](https://playwright.dev/docs/library) 참조 가능함.

## 메모리 측정

```powershell
.\scripts\measure.ps1 -Report measurements\sizes.jsonl
```

RAM 작업 집합·private commit과 GPU local/non-local을 구분함. 합산하지 않으며 Fixture·DWM·전체 시스템 비용을 포함하는 값도 아님. 실행 로그는 `measurements/`에 생성되어 Git 추적에서 제외됨. 검증에 사용한 합성 결과만 `docs/results/`에 별도 보존함.

전체 요구사항은 [설계서](PROJECT_SPEC.md), 초기 결과는 [1단계 결과](docs/POC_RESULTS.md), 환경은 [환경 기록](docs/ENVIRONMENT.md)에 기록함.
