# KAKAO-DARK-MODE

Windows 카카오톡 화면을 원본 변경 없이 어둡게 표시하기 위한 개인용 `WindowShade` 프로젝트임. **현재 산출물은 합성 시험 창 전용 C++ PoC이며 실제 카카오톡 적용 프로그램이 아님.**

- C++20 / Win32 / C++/WinRT / D3D11 / DirectComposition 사용함
- .NET·WPF·브라우저 UI·자체 엔진 DLL을 사용하지 않음
- GPU 내부 색상 변환, 고정 버퍼 재사용, 해제 시 캡처·GPU 자원 반환을 지향함
- 카카오톡 파일·메모리·DB·통신을 변경하지 않음
- 메시지·창 제목·화면 이미지를 진단 로그에 저장하지 않음
- 카카오톡 및 카카오의 공식 제품과 무관함

## 빌드

Windows x64, Visual Studio 2022 C++ Build Tools, Windows SDK **10.0.22621.0** 필요함. 외부 패키지 다운로드 없이 SDK의 C++/WinRT와 FXC를 사용함.

```powershell
.\scripts\build.ps1
```

출력: `build\Release\WindowShade.Poc.exe`, `build\Release\WindowShade.Fixture.exe`임. 시스템 VC Runtime DLL이 필요하며 설치 프로그램은 포함하지 않음.

## 최소 검증 실행

```powershell
$fixture = Start-Process .\build\Release\WindowShade.Fixture.exe -PassThru
.\build\Release\WindowShade.Poc.exe --fixture-pid $fixture.Id --seconds 600 --report measurements\manual.jsonl
```

1. Fixture의 입력창이 나타난 뒤 PoC를 실행함. 두 프로세스는 별개임
2. **1 Preview**로 캡처·변환 시작함
3. **Mode**로 masked → raw → inverse 순서 전환함
4. **2 Overlay**로 선택한 Fixture의 활성화를 요청함. Windows가 전환을 허용하지 않으면 Fixture를 직접 클릭함
5. 클릭 카운터·목록·텍스트·팝업·Animate로 입력 및 갱신 시험함
6. **Ctrl+Alt+Shift+D** 또는 **3 Stop**으로 화면을 먼저 숨기고 캡처·GPU 자원을 해제함
7. 기본 600초 후 자동 종료됨. `--seconds`는 5~3600초 범위임

PoC는 같은 폴더의 `WindowShade.Fixture.exe`만 허용함. 임의 HWND·다른 앱·전체 모니터를 캡처하는 옵션을 제공하지 않음. 제품용 창 선택·트레이·프로필 기능은 미구현임.

## 메모리 집계

```powershell
.\scripts\measure.ps1 -Report measurements\manual.jsonl
```

RAM 작업 집합·private commit, GPU local/non-local 값을 각각 기록함. GPU 사용량을 RAM과 합산하지 않음. 텍스처 payload 추정치는 실제 할당량과 다르며, Fixture·DWM·다른 프로세스의 사용량은 포함하지 않음. 원시 실행 로그는 `measurements/`에 생성되며 Git 추적에서 제외됨.

## 데스크톱 조작 없는 자동 검증

```powershell
.\scripts\test.ps1 -Scenario Sizes
.\scripts\test.ps1 -Scenario Cycles
```

`Sizes`는 약 80초 동안 별도 합성 창을 뒤쪽에서 640×720 → 1600×1200 → 3840×2160 → 640×720으로 변경하며 캡처·변환·메모리를 측정함. `Cycles`는 유효 프레임을 받은 뒤 캡처·GPU를 해제하는 과정을 100회 반복함. 마우스·키보드 입력이나 다른 앱의 창 조작 없이 자체 시험 프로세스만 제어함.

자동 검증은 오버레이를 사용자 화면에 표시하지 않고 GPU 출력까지 처리함. 실제 오버레이 입력·IME·앞뒤 순서의 통과를 대신하지 않음. WGC를 사용하므로 로그인된 Windows 그래픽 세션이 필요하며 완전한 무화면 서버 시험은 아님.

Playwright는 브라우저·웹 화면 자동화 도구이므로 Win32 HWND·D3D11 오버레이의 직접 시험에 적용하지 않음. 이를 위해 브라우저 UI나 Electron을 제품에 추가하지 않음. [Playwright 공식 지원 범위](https://playwright.dev/docs/library), [Electron 자동화 범위](https://playwright.dev/docs/api/class-electron)

## 상태 및 제약

실측 결과와 시험 범위는 [검증 결과](docs/POC_RESULTS.md), 개발 환경은 [환경 기록](docs/ENVIRONMENT.md), 전체 요구사항은 [설계서](PROJECT_SPEC.md)에 기록함.

현재 셰이더는 왼쪽 15% 열을 보존하는 고정 시험 마스크임. 사진 인식·실제 카카오톡 레이아웃 대응 기능이 아님. 배경과 글자 가독성, 한글 IME, 후보창, 혼합 DPI와 원격접속은 별도의 수용 시험이 필요함.
