# fpvforlaptap

**와이파이 동글 하나로 노트북에서 FPV 드론 영상을 보는 무료 윈도우 프로그램**이에요.
고글이 없어도 5.8GHz 아날로그와 HDZero 영상을 보고 녹화할 수 있어요.

## [⬇️ 프로그램 다운로드](https://github.com/jiwanlee0502-create/fpvforlaptap/releases/latest/download/fpvforlaptap.zip)

![왼쪽에는 채널 메뉴, 오른쪽에는 시험용 영상이 나온 fpvforlaptap 화면](docs/screen.jpg)

- **아날로그**(NTSC, PAL)와 **HDZero** 영상 보기
- 새로 추가한 **RTL8852AU** 칩셋과 기존 **RTL8812BU** 칩셋 **모두 호환**
- 켜져 있는 드론을 찾아 주는 **자동 스캔**
- 보던 영상을 그대로 저장하는 **MP4 녹화**
- 안테나 두 개 중 잘 잡히는 쪽을 골라 쓰는 **다이버시티**
- 영상을 받는 대로 바로 그려서 **지연을 줄인 화면**

## 호환되는 칩셋과 동글

우리가 **새로 추가한 RTL8852AU** 칩셋과 **기존 RTL8812BU** 칩셋, **둘 다 호환돼요.**

| 칩셋 | 동글 | USB ID | 확인 |
|---|---|---|:-:|
| **RTL8852AU** (새로 추가) | TP-Link Archer TX20U Plus | `2357 013F` | ✅ |
| **RTL8812BU** (기존) | TP-Link Archer T3U | `2357 012D` | ✅ |
| **RTL8812BU** (기존) | TP-Link Archer T3U Plus | `2357 0138` | |
| **RTL8812BU** (기존) | TP-Link Archer T4U v3 | `2357 0115` | |
| **RTL8812BU** (기존) | Comfast 등 다른 RTL8812BU 동글 | `0BDA B812` | |

- ✅는 이 프로그램으로 실제 드론 영상을 받아 본 동글이에요.
- 이름이 같아도 USB ID가 다르면 쓸 수 없어요. USB ID는 아래 2단계에서 볼 수 있어요.
- DJI와 Walksnail 영상은 볼 수 없어요.

## 설치하기

**필요한 것:** 윈도우 10 또는 11(64비트) 노트북, USB 3 포트, 위 표에 있는 동글

### 1단계. 프로그램 받기

1. [프로그램 다운로드](https://github.com/jiwanlee0502-create/fpvforlaptap/releases/latest/download/fpvforlaptap.zip)를 눌러 `fpvforlaptap.zip`을 받아요.
2. 받은 파일을 오른쪽 클릭하고 **압축 풀기**를 눌러요.

### 2단계. 동글 드라이버 바꾸기 (처음 한 번만)

> ⚠️ 드라이버를 바꾼 동글로는 **인터넷을 쓸 수 없어요.** 나중에 [되돌릴 수 있어요](#동글을-다시-와이파이로-쓰기).

1. 동글을 허브 없이 노트북의 **USB 3 포트**에 꽂아요.
2. [zadig.akeo.ie](https://zadig.akeo.ie)에서 **Zadig**를 받아 실행해요.
3. 위쪽 메뉴에서 **Options**를 누르고 **List All Devices**를 눌러요.
4. 가운데 목록에서 동글을 골라요. 아래쪽 **USB ID**가 위 표와 같은지 꼭 확인하세요.
   **키보드나 마우스 같은 다른 장치를 고르면 그 장치가 작동을 멈춰요.**
5. 화살표 오른쪽 칸을 **WinUSB**로 두고 **Replace Driver**를 눌러요. (**Install Driver**라고 나오기도 해요.)
6. 1~2분 뒤에 **successfully**라는 말이 나오면 끝이에요.

### 3단계. 실행하기

1. 압축을 푼 폴더에서 **fpvforlaptap.exe**를 더블클릭해요.
2. **Windows의 PC 보호** 창이 뜨면 **추가 정보**를 누르고 **실행**을 눌러요. 개인이 만들어서 서명이 없는 프로그램이라 뜨는 창이에요.
3. 10초쯤 기다리면 동글이 준비돼요.

## 영상 보기

1. 드론을 켜요.
2. **스캔**을 누르면 드론을 찾아서 영상을 보여 줘요. 채널을 알고 있으면 직접 눌러도 돼요.
3. 영상을 더블클릭하면 전체 화면이 돼요.

## 녹화하기

**녹화** 버튼이나 **R** 키를 누르면 시작하고, 한 번 더 누르면 저장돼요.

- **녹화 폴더** 버튼을 누르면 저장된 영상을 볼 수 있어요. (동영상 › fpvforlaptap 폴더)
- 드론을 켜기 전에 눌러 두면 영상이 나올 때부터 녹화해요.
- 1분에 50MB쯤 쓰고, 소리는 녹음되지 않아요.

## 단축키

| 키 | 하는 일 |
|---|---|
| `Tab` 또는 오른쪽 클릭 | 메뉴 숨기기, 보이기 |
| `F11` 또는 더블클릭 | 전체 화면 (나갈 때는 `Esc`) |
| `←` `→` | 채널 바꾸기 |
| `↑` `↓` | 밴드 바꾸기 |
| `1` ~ `8` | 채널 번호 |
| `S` | 스캔 |
| `R` | 녹화 시작, 멈추기 |

## 잘 안 될 때

| 이럴 때 | 이렇게 해 보세요 |
|---|---|
| "동글이 없어요" | 위 표에 있는 동글인지 확인하고, 다른 USB 3 포트에 꽂아 보세요. |
| "드라이버를 바꿔야 해요" | 2단계를 해 주세요. |
| "USB 2로 연결됐어요" | 허브를 빼고, 안쪽이 파란색이거나 SS라고 적힌 USB 3 포트에 꽂아 보세요. |
| "동글을 열지 못했어요" | 동글을 뽑았다가 다시 꽂아 보세요. |
| Zadig 목록에 동글이 없어요 | 동글이 CD 드라이브로 잡혔을 수 있어요. 동글 회사의 와이파이 드라이버를 먼저 설치하고, 다시 꽂은 다음 2단계를 해 보세요. |
| 스캔해도 영상이 안 나와요 | 한 번 더 스캔하거나 채널을 직접 눌러 보세요. |
| 영상이 자주 끊겨요 | 노트북 전원을 연결하고, **수신 › 샘플 속도**를 20 MS/s로 낮춰 보세요. |
| 화면에 가로로 어긋난 줄이 보여요 | **화면 › 수직 동기**를 켜 보세요. 대신 영상이 조금 늦어져요. |
| MFPlat.DLL이 없다고 나와요 | 윈도우 N 또는 KN 버전이에요. 윈도우 설정의 **선택적 기능**에서 **미디어 기능 팩**을 설치해 주세요. |

그래도 안 되면 [Issues](https://github.com/jiwanlee0502-create/fpvforlaptap/issues)에 남겨 주세요. 프로그램 폴더에 있는 `fpvforlaptap.log` 파일을 함께 올려 주시면 원인을 찾기 쉬워요.

## 동글을 다시 와이파이로 쓰기

1. 시작 버튼을 오른쪽 클릭하고 **장치 관리자**를 열어요.
2. **범용 직렬 버스 장치** 아래에 있는 동글을 오른쪽 클릭하고 **디바이스 제거**를 눌러요.
3. **드라이버를 제거**하는 칸에 체크하고 **제거**를 눌러요.
4. 동글을 뽑았다가 다시 꽂아요.

## 알아 두세요

- 이 화면만 보고 드론을 날리지 마세요. 영상이 갑자기 끊길 수 있어요.
- 내 드론이나 허락받은 드론의 영상만 보세요.
- 영상을 받기만 하는 프로그램이에요. 전파를 내보내지 않아요.
- RTL8852AU는 TX20U Plus 한 개로만 확인했어요. 다른 TX20U Plus에서는 안 될 수도 있어요.
- HDZero는 시험용 신호로만 확인했어요.

## 개발자에게

[WinLibs](https://winlibs.com)의 GCC(UCRT, 64비트)를 받아 `mingw64\bin`을 PATH에 넣고 이렇게 만들어요.

```
cmake -S native -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target fpvforlaptap
```

- 윈도우 프로그램: [native/windows](native/windows)
- 새로 추가한 RTL8852AU: [ax8852a.cpp](third_party/wifi-sdr/src/ax8852a.cpp), [만든 과정](third_party/wifi-sdr/tools/ax8852a/README.md)

## 출처와 라이선스

fpvforlaptap은 안드로이드 앱 [fpvDROID](https://github.com/Auburn/fpvDROID) 0.1.0을 윈도우 노트북용으로 고친 프로그램이에요.
fpvDROID는 [kepyur](https://github.com/gilankpam/kepyur), [Play RX](https://github.com/scerstt/PlayRX), [wifi-sdr](https://github.com/snokvist/wifi-sdr), [devourer](https://github.com/OpenIPC/devourer), [hdzero-goggle](https://github.com/hd-zero/hdzero-goggle), [FPVDesktopWiFiReceiver](https://github.com/Pwn3dP4nd4/FPVDesktopWiFiReceiver)를 바탕으로 만들어졌어요. 만들어 주신 분들께 감사드려요.

라이선스는 [GPL-2.0](LICENSE)이에요. 누구나 쓰고, 고치고, 나눌 수 있어요. 다른 사람에게 나눌 때는 소스코드도 함께 공개해야 해요. 함께 쓰인 다른 프로그램의 라이선스는 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)에 있어요.

*In English: fpvforlaptap turns a Windows laptop and a USB Wi-Fi adapter (RTL8852AU or RTL8812BU) into a 5.8 GHz FPV video receiver, analog and HDZero. It is a Windows port of fpvDROID.*
