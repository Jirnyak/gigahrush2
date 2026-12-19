# КЛАДБИЩЕ ВЕТОК — что снесено 2026-09-13 и куда смотреть, если понадобится

**ИСПОЛНЕНО.** Снесено 14 локальных веток и 10 рабочих деревьев, 7 веток на
`origin`. После уборки в репозитории осталось ТРИ ветки: `main`, `gh-pages`,
`backup/origin-main-2026-08-06` (плюс четыре dependabot-PR). `ctest 8/8` на
`main` после уборки — сборка не заметила.

Уборка по решению владельца: разработка вернулась в `main`
([AGENTS.md](../AGENTS.md)), всё остальное — мусор или архив.

**Перед сносом каждая ветка проверена на уникальное содержимое.** Ниже записаны
хеши концов. Git держит недостижимые объекты до сборки мусора, GitHub — дольше;
`git fetch origin <хеш>` или `https://github.com/Jirnyak/gigahrush2/commit/<хеш>`
поднимет любую из них, пока объекты живы. Это не обещание вечного хранения, а
адрес на случай «а вдруг».

## Снесено — содержимое УЖЕ в main (проверено файлом, не на память)

Агентские рабочие деревья лета, коммиты недостижимы, но код переделан и посажен
позже другими коммитами:

| Ветка | Конец | Что несла | Где это в main |
|---|---|---|---|
| `worktree-agent-a124bfcec402f1291` | `a37abce6` | walk_bits, suite_walkbits, room zones по битсету | `src/world/`, `tests/suite_walkbits.inl` |
| `worktree-agent-a4d979897e35a9f20` | `2f6c39c5` | то же + этап 1 верле | там же + `src/render/verlet_pass.h` |
| `worktree-agent-a574b3904b3a3530b` | `11dd5786` | VerletPass, verlet_sim.comp, GIGA_VERLET_PIN | `src/render/verlet_pass.h` |
| `worktree-agent-ad7fe295eb2be4d2b` | `8593ce92` | то же | там же |
| `worktree-agent-a2f503f1f5ce03178` | `b1a49294` | light_vis_bake, RebakeScheduler | `src/game/light_vis_bake.cpp` |
| `origin/light-vis-wip` | `b1a49294` | те же два коммита | там же |
| `worktree-agent-a797004f3252138e9` | `b974ce6a` | sub_march в los (пуля бьёт в субвоксель) | `src/world/los.h` |
| `worktree-agent-a9eee785e0b196164` | `6efbbaf7` | кап → каллер, проп-буфер диапазонами | `kRootPropInstances` в `main.cpp` |
| `worktree-agent-ac287eb16a64de69d` | `b1ccaa98` | лампы GpuHandoff + neon_tube | `src/render/verlet_pass.h`, `materials.csv` |
| `worktree-agent-acd5648e2f61969aa` | `350e683f` | клетка светосетки 256 Б (63 id) | `gpu_light_grid.h` `kGridCellBytes` |

`CONTINUE.md` помечал `a2f503f1f5ce03178` как «НЕДОДЕЛАНО, 2 коммита не в
torus». **Пометка протухла**: свет-бейк закрыт 2026-08-20, оба коммита по
содержанию в линии.

Ветки с НУЛЁМ уникальных коммитов (целиком содержатся в `main`), снесены без
оговорок: `torus`, `verlet-walkbits-clean`, `pick/marko-2026-08-13`,
`backup/origin-main-2026-08-15`, `marko/megastructure`,
`worktree-agent-a1fafc9ef846f1559`.

## Снесено — разобрано и ОТВЕРГНУТО ревью

78 коммитов marko1olo от 6–13 августа. Разбирались поштучно (пачки 13 и 15
августа; из всей партии уцелел один fast travel), вердикт записан в истории
`main` коммитом `cb7c141a` «правки мегаструктуры отвергнуты ревью (§55, §56)».

| Ветка | Конец | Коммитов |
|---|---|---|
| `origin/fix-z-axis-hardcodes` | `c9c28fff` | 38 |
| `origin/rescue/gemini-problem11-and-zaxis` | `37544f4e` | 40 |

## ОСТАВЛЕНО намеренно

> **2026-12-02: обе ветки ниже на GitHub уже сняты** — `git ls-remote` на
> Jirnyak и на TENEVIKS даёт одну `main` (решение владельца 2026-10-06 «одна
> только ветка, main», `27eff616`). Когда и кем сняты, коммитом не записано;
> ссылки на `backup` нет и в рабочем клоне (`git for-each-ref`).
>
> **Уборка 2026-12-02 (решение владельца «чтобы было чисто»).** С Jirnyak сняты
> все 9 тегов (на TENEVIKS их не было): восемь `marko1olo-*` (снимки его линий
> 5–14 августа, до 51 коммита вне main, разобраны поштучно тогда же) и
> `light-core-clean-2026-08-23` (целиком в main). Локально сняты ветки `lineb`
> (в main) и `rescue/stash-5b1d444-wip` со stash от 2026-08-02 (правка эпохи
> `prop_placer`, устарела), и восемь рабочих копий `/private/tmp/gh2-*`: всё их
> содержимое сверено с main (дошло, иногда под другим хешем — например
> `9d4febf6` → `b894e661`, — либо устарело); в `gh2-gait` поверх `eea58a67`
> лежали лишь помеченный «не в дерево» замер и случайно применённый тот же
> августовский stash. Теги и ветка `rescue` сохранены вне репозитория:
> `~/gigahrush2-archive/tags-and-rescue-2026-12-02.bundle` на машине владельца
> (127 МБ, `git bundle verify` — okay; вернуть — `git fetch <bundle> 'refs/*:refs/*'`).

* **`gh-pages`** — ветка развёртывания GitHub Pages. Снести = убить сайт.
* **`backup/origin-main-2026-08-06`** — **902 уникальных коммита**, дореформенная
  `main` до нещадной чистки. Единственная копия того состояния; ветка так и
  названа. Сносить такое отдельным решением, а не заодно с уборкой.
* **`dependabot/github_actions/*`** (4 шт.) — не мусор, а открытые PR на подъём
  версий GitHub Actions (checkout 4→7, deploy-pages 4→5, upload-pages-artifact
  3→5, configure-pages 4→6). Удаление ветки закрывает PR; их надо либо влить,
  либо закрыть осознанно.

## Теги `keep-marko-core-*` — сняты 2026-12-19

Решение владельца 2026-12-19 (вопрос с вариантами; ответ — «снести 23 keep-marko, релиз
оставить»): в репозитории одна ветка `main`. 23 тега на `Jirnyak/gigahrush2` закрепляли
отклонённые правки ядра роя marko. Сняты `git push --delete`; коммиты остаются у автора
локально, вернуть тег — `git push origin <хеш>:refs/tags/<имя>`. Тег релиза озвучки
`voicepacks-v2-2026-12-19` оставлен: на нём висит GitHub Release с паками.

| Тег | Коммит |
|---|---|
| `keep-marko-core-a1-mob-silhouettes` | `3c07ff858d5b18720f9e9e5bc7536e68e9319857` |
| `keep-marko-core-appearance-32-and-headgear` | `57b7397d73c35b9d83c588bee295cd72e46db4a1` |
| `keep-marko-core-build-pins-and-gates` | `ad119fca82b0a18c503a108e2ed63299b79b3658` |
| `keep-marko-core-combat-ux-fixes` | `37aac6ae1ee7a1c8bc761da87016a7310a891485` |
| `keep-marko-core-death-modes-jg1` | `ddf6b5e2dc06d72c36e6429108e50436f1e8977f` |
| `keep-marko-core-decoy-throw` | `89bbb98394331d302997d439db70658fb454fc8e` |
| `keep-marko-core-hands` | `77fbe1d466d21f3244cde481277a57c8bc7c4cd7` |
| `keep-marko-core-hermetic-doors` | `6e324d30c1694284c923376a1f22f176f6fe5e82` |
| `keep-marko-core-ladder-and-sdk-green` | `d291ece2e0f9cb10e95efa2cefd0546a1812a5ea` |
| `keep-marko-core-msvc-build-unblock` | `f89aa409e8a76e3ed10c13b69923b7aa089c79c7` |
| `keep-marko-core-procedural-bloknet-and-notes` | `5e95f63d06dc7f8e411d68a6e4abf61760f61270` |
| `keep-marko-core-procedural-speech-grammar` | `3ab42a18f6bbc949ee7a7f22ccbfbf276bdb393f` |
| `keep-marko-core-programs-world-consequences-b26-b27` | `361b2188b183150520cb0965531149427b5ed19c` |
| `keep-marko-core-purge-legacy` | `84c0ef5cad84767eeb53527fe13af22e8c22e7f6` |
| `keep-marko-core-quests-stock` | `561fffe0efb4ae99f29689c02112475cd4096293` |
| `keep-marko-core-sense-gas` | `f21eab31aeba9c79740689ceedacef15f109b807` |
| `keep-marko-core-shooter-gamefeel-g4-b19` | `066edf921a2d20d59696edcc1b1616f196e9574c` |
| `keep-marko-core-sound-hooks` | `fce0dd6f51ff9824a14529a527888ec36c7213db` |
| `keep-marko-core-sound-pack-wiring` | `4fe611005be463b093384634e525afc5be2e0fe0` |
| `keep-marko-core-spawn-safety` | `1df6198ab8a2992a957b86361809d7b5d5d50f49` |
| `keep-marko-core-stealth-detection-data-driven` | `5954e6496fcdd18153a1e6d1e4ef23eaee8655dc` |
| `keep-marko-core-trim-doors-and-writers` | `010046d94fea80d79f964d55a2f8a382c41b4983` |
| `keep-marko-core-u16-ids` | `1c66fb0f9d596e5d8c4f52c9234a220fd2715df0` |
