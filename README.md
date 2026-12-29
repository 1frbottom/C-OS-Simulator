# OS Kernel Subsystem Simulators in C

운영체제의 3대 핵심 서브시스템(**멀티코어 CPU 스케줄러**, **가상 메모리 Demand Paging**, **Unix 스타일 Inode 파일시스템**)의 내부 동작 원리와 메모리 레이아웃을 외부 라이브러리 없이 순수 **C (GCC)** 로 직접 구현한 시뮬레이터 모음입니다.

* **개발 기간:** `2025.03 ~ 2025.06` (2025-1학기 운영체제 설계 프로젝트)
* **개발 인원:** `1명`
* **사용 기술:** `C (GCC)`, `Linux Kernel Intrusive Linked List (list.h)`, `Binary I/O`

---

## 디렉터리 구조

```text
c-os-kernel-simulator/
├── 01_cpu_scheduler/
│   ├── list.h                  # Linux 커널 침투형 이중 연결 리스트 (list_head / container_of)
│   ├── dual_cpu_io.c           # 듀얼 CPU 로드밸런싱 · Context Switch · I/O 대기 시뮬레이터
│   └── dual_cpu_migration.c    # 유휴 코어 발생 시 동적 프로세스 마이그레이션 시뮬레이터
├── 02_demand_paging/
│   ├── paging_1level.c         # 단일 계층(1-Level) 페이지 테이블 기반 Demand Paging
│   └── paging_2level.c         # 2단계 계층형(L1 → On-Demand L2) Demand Paging
├── 03_inode_filesystem/
│   ├── fs_inspector.c          # 4KB 파일시스템 이미지(Superblock · Bitmap · Inode) 파서
│   └── fs_reader.c             # Direct + Single Indirect 블록 체인 추적 기반 파일 Read 엔진
└── samples/                    # 모듈별 동작 검증용 샘플 바이너리 입력
```

---

## 1. Dual-CPU Process Scheduler (`01_cpu_scheduler`)

### 핵심 구현
* **Linux 커널 침투형 리스트(`list_head`) 기반 다중 큐 제어:** `Process` 구조체 내부에 `job`, `wait`, `ready` 리스트 노드를 값으로 내장하고 `container_of` 매크로를 사용해, 상태 전이 시 별도의 노드 래퍼 동적 할당 없이 포인터 연결만 `O(1)`로 갱신합니다.
* **상태 기반 로드밸런싱:** 프로세스 도착 시 각 코어의 `readyQ` 대기 수와 `IDLE_PID` 실행 여부를 함께 판별해 유휴 코어에 우선 할당하며, 문맥 교환 지연(`10 clocks`)과 I/O 버스트를 클럭 단위로 시뮬레이션합니다.
* **유휴 코어 동적 마이그레이션 (`dual_cpu_migration.c`):** 한쪽 CPU가 유휴 상태에 진입하면 바쁜 CPU `readyQ`의 뒤쪽 절반(`readyQ_size / 2`)을 `list_for_each_entry_safe_reverse`로 안전하게 분리해 `waitQ`로 옮기고, 이관 지연(`30 clocks`) 후 실행 큐에 합류시킵니다.
* **메모리 관리:** 종료된 프로세스 및 시뮬레이션 종료 시 각 큐에 남은 동적 명령어 배열(`ops`)과 프로세스 구조체를 전수 해제합니다.

### 빌드 및 실행 예시
```bash
gcc -O2 -Wall -Wextra 01_cpu_scheduler/dual_cpu_migration.c -o dual_cpu_migration
./dual_cpu_migration samples/sched_migration_sample.bin
```

```text
0000 CPU1: Loaded PID: 000	Arrival: 000	Codesize: 002
0000 CPU2: Loaded PID: 001	Arrival: 000	Codesize: 002
...
0066 CPU2: Switched	from: 005	to: 100
0086  CPU2: Migrate : COMPLETED!	PID: 004
0096 CPU2: Switched	from: 100	to: 004
0130 CPU1: Switched	from: 000	to: 002
0141 CPU2: Switched	from: 004	to: 100
*** TOTAL CLOCKS: 0170 CPU1 IDLE: 0010 CPU2 IDLE: 0097 CPU1 UTIL: 94.12% CPU2 UTIL: 42.94% TOTAL UTIL: 68.53%
```

---

## 2. Virtual Memory Demand Paging (`02_demand_paging`)

### 핵심 구현
* **원시 물리 주소 공간(`PAS`) 바이트 배열 직접 매핑:** PCB 구조체와 분리된 단일 `unsigned char* pas` 버퍼 위에 포인터 오프셋 연산만으로 4바이트 `PTE(frame, vflag, refCnt, pad)` 테이블과 실제 데이터 프레임을 함께 배치합니다.
* **1-Level vs 2-Level 계층형 페이지 테이블 비교:**
  * `paging_1level.c`: 프로세스 생성 시 전체 가상 주소 공간을 커버하는 연속 프레임을 고정 선점합니다.
  * `paging_2level.c`: 초기에는 `L1 Page Table` 1프레임만 할당하고, `L2 Page Table`은 실제 Page Fault 발생 시점에 On-Demand로 동적 할당하여 미참조 가상 주소 구간의 테이블 프레임 낭비를 제거합니다.
* **Out-of-Memory 경계 방어:** 물리 프레임 고갈 검사를 Fault 카운트 증가 및 PTE 갱신보다 먼저 수행해 메모리 부족 시 페이지 테이블 상태가 오염되지 않도록 방어합니다.

### 빌드 및 프레임 절감 비교 예시
```bash
gcc -O2 -Wall -Wextra 02_demand_paging/paging_1level.c -o paging_1level
gcc -O2 -Wall -Wextra 02_demand_paging/paging_2level.c -o paging_2level

./paging_1level samples/paging_sample.bin
./paging_2level samples/paging_sample.bin
```

동일한 희소 페이지 참조 입력(`pageSize=32B, VAS=64 pages`) 기준:
* **1-Level Paging:** 프로세스당 고정 8프레임 테이블 선점 → **총 22 프레임 사용**
* **2-Level Paging:** L1(1프레임) + 참조된 구간의 L2만 동적 할당 → **총 12 프레임 사용 (프레임 사용량 약 45% 절감)**

```text
# 2-Level Demand Paging 출력
** Process 000: Allocated Frames=006 PageFaults/References=005/006
(L1PT) 000 -> 002
(L2PT) 000 -> 003 REF=002
(L2PT) 001 -> 006 REF=002
(L1PT) 002 -> 009
(L2PT) 018 -> 010 REF=002
** Process 001: Allocated Frames=006 PageFaults/References=005/005
...
Total: Allocated Frames=012 Page Faults/References=010/011
```

---

## 3. 4KB Inode Filesystem Parser & Reader (`03_inode_filesystem`)

### 핵심 구현
* **바이너리 디스크 레이아웃 직렬 매핑:** 패딩을 맞춘 `Superblock(256B)` · `Inode[16](512B)` · `DataBlock[208](3,328B)` 구조체 설계를 통해 4,096B 디스크 이미지를 단일 버퍼로 읽어들이고 Inode/블록 할당 비트맵을 검증합니다.
* **Direct & Single Indirect 블록 역참조 (`fs_reader.c`):** 소형 파일은 `Direct Block(최대 3개)`에서 즉시 읽고, 초과 크기의 파일은 `Indirect Block(16B)` 내부의 1바이트 블록 인덱스 테이블(`0xFF` 종단)을 순회해 파편화된 데이터 블록을 순서대로 재조립합니다.
* **잔여 바이트 기반 안전 복사:** 파일 전체 크기(`in->size`)에서 현재까지 읽은 바이트 수를 차감해 마지막 블록의 유효 길이만 복사함으로써 버퍼 오버리드를 방지합니다.

### 빌드 및 실행 예시
```bash
gcc -O2 -Wall -Wextra 03_inode_filesystem/fs_reader.c -o fs_reader
./fs_reader samples/fs_sample.bin
```

```text
CMD : READ syslog.txt
Inode [01]: syslog.txt (file size : 69 B)
Block [02] Direct: [0000] Kernel in
Block [03] Direct: it OK | [0030] D
Block [04] Direct: ual-CPU schedule
Block [05] Indirect Table: 6, 7
Block [06] Indirect: r & 2L paging ac
Block [07] Indirect: tive!
File Contents: [0000] Kernel init OK | [0030] Dual-CPU scheduler & 2L paging active!
```
