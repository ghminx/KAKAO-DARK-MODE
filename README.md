# KAKAO DARK

Windows 카카오톡을 원본 변경 없이 어둡게 표시하는 개인용 실험 버전임. 화면 제목은 **KAKAO DARK**, 실행 파일은 `WindowShade.exe`임. C++20 / Win32 / C++/WinRT / D3D11 / DirectComposition만 사용함.

- .NET·WPF·브라우저 UI·자체 엔진 DLL을 사용하지 않음
- 캡처 1개·작업 텍스처 1개·출력 버퍼 2개를 사용함
- 메시지 송수신·입력 중계·카카오톡 파일·DB·메모리 변경을 수행하지 않음
- 화면 픽셀은 GPU/메모리에서 처리하며 메시지·창 제목·화면 이미지를 로그에 저장하지 않음
- 카카오 및 카카오톡의 공식 제품과 무관함

## 카카오톡 적용

`build\Release\WindowShade.exe`를 실행함. 최초 실행은 캡처 비활성 상태임. 저장된 자동 적용 설정이 있으면 사용하는 카카오톡 창을 찾아 연결함.

1. 카카오톡에 로그인하고 적용할 창을 열어 둠
2. KAKAO DARK의 **창 다시 찾기** 후 후보를 선택함. 표시되는 실행 경로 확인 필요함
3. **로그인된 카카오톡의 적용할 창임을 확인** 항목을 선택함
4. **미리보기**를 누른 뒤 **변환 영역 선택**으로 미리보기 이미지를 드래그함
5. **사진 보호 영역**으로 사진·아바타 영역을 지정함. 초기값은 왼쪽 30% 전체 보호임
6. 원본 색상 보존과 가독성을 확인한 뒤 **저장 후 적용**함. 실행 경로·창 구조·영역·배율·자동 적용 상태가 저장됨
7. 이후 같은 종류의 카카오톡 창을 사용하면 자동 적용됨. 프로그램·카카오톡 재시작 후에도 설정이 유지됨
8. **자동 적용 해제** 또는 **Ctrl+Alt+Shift+D**로 오버레이와 자동 적용을 끔. 해제 상태도 저장됨. 다시 켤 때 상단 체크박스 사용 가능함

초록 테두리는 변환 영역, 주황 테두리는 보호 영역임. 보호 영역은 변환 영역보다 우선함. 변환 영역을 지정하지 않으면 적용되지 않음. 현재 각 영역은 직사각형 1개씩 지원하며 사진 자동 인식 기능은 없음.

저장 위치는 `%LOCALAPPDATA%\WindowShade\settings.txt`임. 창 제목·대화 상대 이름·화면 이미지를 저장하지 않음. Windows 시작 시 프로그램 자동 실행 등록은 포함하지 않음.

메모리 절약을 위해 캡처 엔진은 하나만 유지하며 **현재 사용하는 등록된 창 1개**에 자동 전환함. 새 창 종류는 최초 영역 확인이 필요함. 다른 앱·미등록 팝업·메뉴가 겹치면 숨김. 크기·배율 변경 시 기존 영역의 고정 거리와 우측·하단 정렬을 재계산하며 범위를 벗어나면 적용하지 않음. 앱 업데이트·레이아웃 변화 이후에는 영역 재확인이 필요함.

**최종 목표는 모든 카카오톡 창의 자동 다크 표시임. 현재 모든 창의 동시 표시·팝업 자동 변환·사진 자동 인식은 미구현임. 실제 카카오톡의 물리 키 입력·한자 후보창·장기 사용 호환성도 최종 판정 전임.** 최신 결과는 [3단계 검증 결과](docs/STAGE3_RESULTS.md)에 기록함.

## 설정 화면

짙은 남색 배경·둥근 버튼·노란색 적용 버튼·한국어 안내를 Win32/GDI로 구현함. 앱 RAM·그래픽 메모리·저장된 창 종류를 표시함. 수치는 프로세스의 실측값이며 전체 PC 사용률이 아님. 막대의 기준값은 자원 제한이나 성능 보장값이 아님.

![KAKAO DARK 설정 화면](docs/results/stage3-dashboard.png)

## 빌드

Windows x64, Visual Studio 2022 C++ Build Tools, Windows SDK **10.0.22621.0** 필요함. SDK의 C++/WinRT와 FXC를 사용하며 외부 패키지를 내려받지 않음.

```powershell
.\scripts\build.ps1
```

주 실행 파일은 `build\Release\WindowShade.exe`임. 별도 시험 도구로 `WindowShade.Fixture.exe`, `WindowShade.InputCheck.exe`, `WindowShade.AutoCheck.exe`가 생성됨. 제품 실행에는 시험 도구가 필요하지 않으며 시스템 VC Runtime DLL은 필요함. 이전 `WindowShade.Poc.exe` 이름은 초기 기록에만 사용함.

## 직접 입력 없는 자동 시험

```powershell
.\build\Release\WindowShade.AutoCheck.exe
.\scripts\test-input.ps1 -ImeOnly
.\build\Release\WindowShade.InputCheck.exe --selector-check
.\build\Release\WindowShade.InputCheck.exe --mask-check
.\scripts\test.ps1 -Scenario Sizes
.\scripts\test.ps1 -Scenario Cycles
```

- `ImeOnly`: 별도 합성 창의 실제 Windows IME로 조합·확정을 수행하고 이벤트·문자열·진행 중 조합 상태를 검증함. 키보드 입력을 전송하지 않음
- `AutoCheck`: 격리된 합성 창·설정 파일로 자동 저장·재시작 복원·재연결·종류 전환·해제 유지·한국어 화면 배치를 검증함. 설정 창만 초점 전환 없이 렌더링하며 실제 카카오톡은 캡처하지 않음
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
