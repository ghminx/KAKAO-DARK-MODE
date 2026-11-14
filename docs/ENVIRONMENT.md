# 최소 검증 환경

- 확인일: 2026-11-14, Asia/Seoul 기준임
- OS: Microsoft Windows 11 Pro, 10.0.26300 빌드임
- 레지스트리의 UBR: 9974임
- C++ 빌드 도구: Visual Studio Build Tools 2022 17.13.35806.99임
- MSVC: 19.43.34808, toolset 14.43.34808임
- Windows SDK: 10.0.22621.0임
- CMake: Visual Studio 내장 3.30.5-msvc23임
- 빌드 구성: Release x64, C++20, `/MD`임
- GPU: NVIDIA GeForce RTX 3090 Ti, driver 32.0.16.1088임
- 추가 GPU: AMD Radeon(TM) Graphics, driver 32.0.21030.2001임
- 실제 D3D11 선택 어댑터: NVIDIA GeForce RTX 3090 Ti임
- D3D feature level: 11.0임
- 시험 대상 모니터: 3840×2160, 175%, DPI 168, DXGI SDR colorspace 0임
- 추가 모니터: 3840×2160 / 175%, 1600×2560 / 200%가 열거됨
- 추가 모니터에서의 캡처·혼합 DPI 이동·음수 좌표 정렬은 아직 검증하지 않음
- 초기 PoC·Fixture의 크기와 SHA-256은 `results/binaries.json`, 후속 실행 파일은 `results/stage2-binaries.json`에 기록함
- 자동 연결·새 설정 화면의 실행 파일 크기와 SHA-256은 `results/stage3-binaries.json`에 기록함. 최신 시험 결과는 `STAGE3_RESULTS.md`에 정리함
- 실제 카카오톡 캡처·입력·메모리 측정은 수행하지 않음
- 위 항목은 초기 조사 당시의 상태임. 후속 실제 카카오톡 자동 캡처·한글 문자열·사용자 개방 팝업·메모리 관측 결과는 `STAGE4_RESULTS.md`에 별도 기록함

## 확인 방법

`scripts/build.ps1`로 실제 컴파일·링크를 완료함. OS·드라이버는 CIM으로 확인하고, 실제 GPU와 colorspace는 D3D11/DXGI 실행 로그로 확인함. 모니터 구성은 agent-desktop으로 확인함.

프로그램의 manifest는 `asInvoker`, `uiAccess=false`, `PerMonitorV2`임. Windows 권한 상승·보안 설정 변경·추가 도구 설치 없이 실행함. 명령 실행 도구의 접근 제한 밖에서 빌드·관찰한 것은 Windows UAC 관리자 실행을 의미하지 않음.

## 측정 지표

- `working_set_bytes`: `GetProcessMemoryInfo`의 `WorkingSetSize`임. 프로세스에 상주한 공유 페이지가 포함될 수 있음
- `private_commit_bytes`: 같은 API의 `PrivateUsage`임. 현재 물리 RAM 점유와 동일한 지표가 아님
- `gpu_local_bytes` / `gpu_nonlocal_bytes`: `IDXGIAdapter3::QueryVideoMemoryInfo`의 프로세스별 `CurrentUsage`임
- `surface_payload_bytes_estimate`: 현재 최종 PoC에서 `폭 × 높이 × 4 × 4`임. 캡처 1개·작업 1개·출력 2개의 픽셀 payload 계산값이며 실제 GPU 할당 측정값이 아님. 초기 2버퍼 실험 로그는 5개 표면 기준임
- 메모리 단위: 1MiB = 1,048,576바이트임
- RAM·GPU 수치를 단순 합산하지 않음. Fixture·DWM·전체 시스템의 추가 비용은 별도로 판단해야 함

## 공식 근거

- [프로세스 메모리 지표](https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-process_memory_counters_ex)
- [프로세스 GPU 메모리 지표](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_4/nf-dxgi1_4-idxgiadapter3-queryvideomemoryinfo)
- [캡처 프레임 풀의 버퍼 수·크기](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.direct3d11captureframepool.createfreethreaded)
