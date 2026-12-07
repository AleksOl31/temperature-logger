# Реестр build-каталогов — MAINT-01

Снимок от 7 декабря 2026 г. Размер и время относятся к фактическому содержимому каталога. Имена профилей и связь с preset-ами определены по имени каталога; единственный источник настроек — `CMakePresets.json`.

| Путь | Файлов | Размер, B | Последнее изменение | Профиль | Связь с preset | Класс |
| --- | ---: | ---: | --- | --- | --- | --- |
| `build` | 19304 | 273525268 | 2026-12-02 11:29:43 UTC | legacy mixed build/cache | not one clean preset; contains historical evidence | REVIEW |
| `build-arm-t1-host` | 126 | 5811092 | 2026-12-01 05:36:11 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-arm-t1-host-normal` | 192 | 5291215 | 2026-12-01 05:42:57 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-g1-q1-arm-normal` | 161 | 2015184 | 2026-12-01 08:47:37 UTC | ARM development | recreate using matching named CMake preset | REGENERABLE |
| `build-g1-q1-arm-observe-os` | 161 | 2015871 | 2026-12-01 08:47:58 UTC | ARM observe-only, -Os | recreate using matching named CMake preset | REGENERABLE |
| `build-g1-q1-arm-setup-os` | 161 | 2076667 | 2026-12-01 08:48:20 UTC | ARM UTC Setup, -Os | recreate using matching named CMake preset | REGENERABLE |
| `build-g1-q1-host-diagnostic` | 568 | 8357503 | 2026-12-01 08:46:39 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-g1-q1-host-normal` | 568 | 8250251 | 2026-12-01 08:46:03 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-g1-q1-host-os` | 568 | 5550148 | 2026-12-01 08:47:13 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-g2a-arm-galileosky-test-os` | 163 | 2051545 | 2026-12-01 12:59:35 UTC | ARM G2-H/Galileosky, -Os | G2-H hardware-qualified output | KEEP |
| `build/stage-ux2-q1-g2h-make` | 165 | 2665923 | 2026-12-02 07:19:47 UTC | ARM G2-H UX2, -Os | installed 02.12.2026; source BIN/cache/ELF/map | KEEP |
| `build/repro-g2-h-ux2-qualified` | 163 | 2129703 | 2026-12-07 07:31:26 UTC | isolated ARM G2-H UX2, -Os | MAINT-02B control build; BIN/ELF/map match `stage-ux2-q1-g2h-make` | REGENERABLE |
| `build-g2a-arm-normal` | 163 | 2032700 | 2026-12-01 09:02:52 UTC | ARM development | recreate using matching named CMake preset | REGENERABLE |
| `build-g2a-arm-observe-os` | 163 | 2033395 | 2026-12-01 12:58:48 UTC | ARM observe-only, -Os | recreate using matching named CMake preset | REGENERABLE |
| `build-g2a-arm-setup-os` | 163 | 2094187 | 2026-12-01 12:59:11 UTC | ARM UTC Setup, -Os | recreate using matching named CMake preset | REGENERABLE |
| `build-g2a-host-diagnostic` | 586 | 8618709 | 2026-12-01 13:02:22 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-g2a-host-normal` | 618 | 9020407 | 2026-12-01 13:03:41 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-g2a-host-os` | 586 | 5716384 | 2026-12-01 13:02:29 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-t3bc-host` | 42 | 1470029 | 2026-11-27 13:26:31 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-t3c-arm-normal` | 163 | 2852761 | 2026-12-01 05:53:03 UTC | ARM development | recreate using matching named CMake preset | REGENERABLE |
| `build-t3c-arm-observe-os` | 163 | 2558914 | 2026-12-01 05:53:09 UTC | ARM observe-only, -Os | recreate using matching named CMake preset | REGENERABLE |
| `build-t3c-arm-os` | 163 | 2557555 | 2026-12-01 05:53:06 UTC | ARM normal, -Os | recreate using matching named CMake preset | REGENERABLE |
| `build-t3c-arm-setup-os` | 163 | 2616253 | 2026-12-01 05:53:12 UTC | ARM UTC Setup, -Os | recreate using matching named CMake preset | REGENERABLE |
| `build-t3c-host` | 597 | 8464016 | 2026-12-01 05:53:37 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-t3c-host-diag` | 597 | 8573172 | 2026-12-01 05:53:58 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-t3c-host-normal` | 20 | 792485 | 2026-12-01 05:37:12 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-t3c-host-os` | 597 | 5796500 | 2026-12-01 05:54:19 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-ux1-arm-debug` | 196 | 3953578 | 2026-12-01 06:44:56 UTC | ARM development | recreate using matching named CMake preset | REGENERABLE |
| `build-ux1-arm-observe-os` | 163 | 2562464 | 2026-12-01 06:44:56 UTC | ARM observe-only, -Os | recreate using matching named CMake preset | REGENERABLE |
| `build-ux1-arm-os` | 163 | 2561089 | 2026-12-01 06:44:44 UTC | ARM normal, -Os | recreate using matching named CMake preset | REGENERABLE |
| `build-ux1-arm-setup-os` | 163 | 2623291 | 2026-12-01 07:35:54 UTC | ARM UTC Setup, -Os | recreate using matching named CMake preset | REGENERABLE |
| `build-ux1-host` | 598 | 8746732 | 2026-12-01 08:39:02 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-ux1-host-diagnostic` | 597 | 8575098 | 2026-12-01 08:39:30 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |
| `build-ux1-host-os` | 597 | 5813040 | 2026-12-01 08:39:30 UTC | host tests | recreate using matching named CMake preset | REGENERABLE |

`KEEP` — не удалять; `REGENERABLE` — собирается повторно соответствующим preset-ом; `REVIEW` — смешанный каталог, в котором могут находиться невоспроизводимые read-back/Flash-дампы.
