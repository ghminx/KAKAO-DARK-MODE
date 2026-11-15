# KAKAO DARK

Windows 카카오톡에 다크모드를 자동으로 적용하는 포터블 프로그램임.

![KAKAO DARK 화면](docs/results/stage13-main-window.png)

## Download

[최신 버전 다운로드](https://github.com/ghminx/KAKAO-DARK-MODE/releases/latest)에서 `KakaoDark.exe`를 내려받음. 별도의 설치나 Visual C++ 런타임 설치는 필요하지 않음.

## Method

1. `KakaoDark.exe`를 쓰기 가능한 폴더에 저장하고 실행함.
2. 카카오톡을 열면 다크모드가 자동으로 적용됨.
3. **기본 화면으로** 버튼 또는 `Ctrl+Alt+Shift+D`로 원래 화면을 복원할 수 있음.
4. **컴퓨터 시작 시 자동 실행** 토글로 자동 실행 여부를 설정함.

창을 닫거나 **숨기기**를 누르면 알림 영역에서 계속 실행됨. 완전히 종료하려면 트레이 아이콘 메뉴에서 **완전히 종료**를 선택함.

설정은 실행 파일 옆의 `automatic.txt`에 저장됨. 다른 폴더나 PC로 옮길 때 설정을 유지하려면 이 파일도 함께 옮김. 자동 실행을 사용 중이라면 옮긴 위치에서 다시 실행해 시작 경로를 갱신함.

## Requirements

- Windows 11 x64 및 Windows용 카카오톡
- 설정 저장이 가능한 폴더

## Notes

- 현재 버전은 **PoC**이며 모든 카카오톡 창과 사진·팝업의 표시가 완벽하게 검증되지는 않음.
- 실행 중 Windows 배율 변경 시 화면 캡처 오류가 발생할 수 있음.
- 카카오 공식 제품이 아님.
