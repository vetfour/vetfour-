TIE95 Route A — 32비트 ddraw.dll 프록시 & 런타임 주소 스캐너 (프로토타입)
생성일: 2026-12-25

[왜 이 단계가 필요한가요?]
- 스팀판 TIE95.EXE의 코드 영역(.text)은 SteamStub(.bind 섹션)으로 암호화되어 있어
  디스크 파일만으로는 문자열 출력 함수 주소를 정적으로 읽을 수 없습니다.
- 그래서 게임이 실행되며 메모리에 복호화된 직후, 이 프록시 DLL이 1회 스캔해서
  tie95_korean_log.txt 에 정확한 함수 주소를 기록해 줍니다.

[사용 순서]
1. 빌드 (Visual Studio Build Tools 2022 설치 시, "x86 Native Tools Command Prompt"에서)
   build.bat 실행 → ddraw.dll 생성
2. 적용 (스팀 설치 폴더 루트)
   - 기존 ddraw.dll → ddraw_orig.dll 로 이름 변경 (반드시 백업!)
   - 새로 만든 ddraw.dll 복사
3. 실행 & 로그 회수
   - 게임을 켜서 메인 메뉴까지 띄웠다가 종료
   - 폴더에 생긴 tie95_korean_log.txt 를 쿠크에게 올려 주시면
     바로 그 주소에 한글 TTF 렌더링 후킹 코드를 얹어 드립니다!
