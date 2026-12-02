#pragma once
#include <cstdint>
#include <span>
#include <vector>
#include <unordered_set>
#include <cmath>
#include "core/math.h"
#include "ecs/registry.h"
#include "ecs/components.h"
#include "game/event_bus.h"
#include "game/floor_spec.h" // DeviceBand — полосы устройств строки этажа
#include "game/interact_table.h"
#include "game/particles.h" // the burst a GpuHandoff prop owes the world
#include "game/prop_form_table.h" // FormId — форма составного тела
#include "game/prop_table.h"
#include "world/anchor.h"  // SubVoxelAnchor — ЕДИНАЯ запись якоря (S20.2)
#include "world/surface.h" // SurfaceFace — ответ примитива поверхностей (S10)
#include "world/world.h"
#include "world/level_stack.h"
#include "world/gravity.h" // GravityFrame — кадр тела из частей (S28)


namespace giga::game {

enum class PropFallMode : std::uint8_t {
    SimpleFall,  // 1. Падение AABB на CPU (тяжелые щитки, терминалы)
    RagdollRoll, // 2. Вращение/кувыркание на CPU (лампы, ведра, стулья)
    GpuHandoff   // 3. Уничтожить сущность, осколки — всплеск в GPU-пул частиц
};

// Запись якоря переехала в движок ([world/anchor.h], D.1): одна и та же
// структура — ECS-компонент пропа, оба конца антуража, мировой линк цепи.
using giga::SubVoxelAnchor;

// Yaw настенного пропа ВЫВОДИТСЯ из грани якоря: размеры props.csv авторские
// для yaw-0 панели лицом по ±Y (width=X, thickness=Y), X-стена — четверть
// оборота. Z-грани (пол/потолок) поворота не диктуют — там yaw остаётся
// размещению. Единственный словарь «грань → поворот»; вывод по месту спавна —
// дефект (кнопка лифта стояла ребром: dress_lift_portals не передавал yaw).
// ГРАНИЦА ЧЕСТНОСТИ (названа 2026-11-08): этот словарь даёт РЫСКАНЬЕ, и щиток на
// Z-грани (режим Zero) им не повернуть. С 2026-12-01 ориентация пропа —
// кватернион ([PropMesh] ниже), и полный поворот модуль задаёт универсальным
// глаголом (`place_prop_at`, `prop_orient_on_face`); три позы остались на рысканье.
inline float prop_wall_yaw(std::uint8_t face) {
    return anchor_face_axis(face) == 0 ? 1.5707963267948966f : 0.0f;
}

// The KIND is a row of data/interactables.csv ([interact_table.h] — generated
// enum, so a new interactive is a CSV row, never an enum edit here). Поле
// reachM СНЕСЕНО 2026-11-07 вместе с колонками props.csv reach_mm и
// interactables.csv reach_m: оно стало write-only (шесть писателей, ноль
// читателей в проде) — досягаемость выводится из РОСТА смотрящего
// (body_reach, [game/embody.h]), цель reach не задаёт (решение владельца,
// лифт-лимб 1).
struct Interactable {
    using Kind = InteractKind;
    Kind kind = Kind::Terminal;
    bool active = true;
    InteractId row = kNoInteract; // строка смысла data/interactables.csv (П4б)
};

// Filter tags live in ecs/components.h (core) so the body collector
// (render/body_instances.h) can skip StaticPropTag
// without including the game layer. Re-export into game:: for existing call sites
// that write game::StaticPropTag / game::DynamicBodyTag / game::PropMeshTag.
using StaticPropTag  = giga::StaticPropTag;
using DynamicBodyTag = giga::DynamicBodyTag;
using PropMeshTag    = giga::PropMeshTag;


// GPU mesh skin payload for PropPass ([jirnyak.md] §18 — PropPass is a passive
// skin over reg.view<Transform, PropMeshTag>()). shape is the PropShape ordinal
// from render/prop_mesh.h; game never includes render headers — main maps
// shape -> gpu::PropShape when uploading instances.
// ОРИЕНТАЦИЯ — КВАТЕРНИОН (2026-12-01, владелец: «модуль = редактор; ставить с
// ориентацией что угодно»): прежде здесь был один скаляр `yaw`, и вещь на боку,
// трубу вдоль стены или панель на Z-грани выразить было нечем. Рысканье
// осталось удобной формой спавна (`quat_about_z`), хранится — полный поворот.
struct PropMesh {
    std::uint8_t shape     = 0;
    quat         q{};
    vec3         scale{1.0f, 1.0f, 1.0f}; // authored size (props.csv size_*_m)
    std::uint8_t matId     = 0;
    std::uint8_t emissive  = 0;
    std::uint8_t flags     = 0;
    std::uint8_t animPhase = 0;
};

// PropLight, ShieldProgram, stamp_shield_programs, assign_lamp_shields и
// collect_static_prop_mesh_instances переехали в навес света L5 ([game/prop_light.h]).
struct FloorRooms;
struct Room;

// Headless POD mirror of gpu::PropInstance for tests / main upload.
// Collect only StaticPropTag entities (detached props go to the body collector).
struct PropMeshInstance {
    std::uint8_t shape     = 0;
    vec3         origin{0.0f, 0.0f, 0.0f};
    quat         rot{};
    vec3         color{0.8f, 0.8f, 0.8f};
    vec3         scale{1.0f, 1.0f, 1.0f}; // authored size (props.csv size_*_m)
    std::uint8_t matId     = 0;
    std::uint8_t emissive  = 0;
    std::uint8_t flags     = 0;
    std::uint8_t animPhase = 0;
};

// AngularVelocity + Rotation live in ecs/components.h (core) so physics_step
// can integrate them without src/sim including src/game. [jirnyak.md] §18.

struct PendingDetachedProp {
    Entity entity;
    PropFallMode mode;
    vec3 pos;
    vec3 impulse;
    vec3 color;
    std::uint32_t meshKind;
};

// InteractionHit / find_nearest_interactable / interaction_step /
// prop_interact_step СНЕСЕНЫ 2026-11-07 (инкремент B лифт-лимба): прод звал
// их нулём мест (две отложки wired §52 это и фиксировали), жила пара только
// тестами, проверявшими сами символы — критерий сноса [purge-2026-09-30].
// Выбор цели интеракции — ЗАКОН ФОКУСА ([game/focus.h]): прицел + вывод
// досягаемости из роста (body_reach), дистанционного пути больше нет.

// ── Публичный API ───────────────────────────────────────────────────────────────

// Spawn a static anchored prop. `layer` is stamped on Transform so multi-layer
// streamer slots do not leak props across floors. `meshKind` is the PropShape
// ordinal stored on PropMesh (GPU skin). Optional `yaw`/`emissive`/`matId`/
// `animPhase` fill the rest of the PropPass instance payload.
// [jirnyak.md] §18.
// `gateAnchor=false` — ЕДИНСТВЕННО для пути восстановления снимка (S20.6):
// запись обязана родить сущность даже над мёртвым якорем, потому что судьбу
// решает якорная проба restore (закон 3 — честный детач), а не молчаливая
// потеря вещи. Любой другой писатель обязан оставить гейт: спавн и проба
// живости задают ОДИН вопрос.
Entity spawn_prop(Registry& reg, const World& world, const vec3& worldPos,
                  const SubVoxelAnchor& anchor, Interactable::Kind kind,
                  PropFallMode fallMode, const vec3& color, std::uint32_t meshKind,
                  LayerId layer = 0, float yaw = 0.0f,
                  std::uint8_t emissive = 0, std::uint8_t matId = 0,
                  std::uint8_t animPhase = 0, std::uint8_t flags = 0,
                  bool gateAnchor = true);

// Какой строкой props.csv рождён проп. Ставится только табличным спавном —
// проп без PropOf (тест-шар spawn_prop) не имеет строки и глаголов (S12.3).
struct PropOf {
    PropId id;
};

// Spawn from data/props.csv row (PropId) — pure model only (П4в): shape,
// fallMode, color, emissive, matId, mass, size (and charge until
// everything-is-matter). Does NOT attach Interactable or room supply; callers
// hang Interactable/PropLight via attach_prop_interact / attach_prop_light.
Entity spawn_prop_from_id(Registry& reg, const World& world, const vec3& worldPos,
                          const SubVoxelAnchor& anchor, PropId id,
                          LayerId layer = 0, float yaw = 0.0f,
                          std::uint8_t animPhase = 0, std::uint8_t flags = 0,
                          bool gateAnchor = true);

// Spawn a bare anchored carrier without a 3D prop model (CANON S32 П4в): e.g.
// wall switch, bare light fixture, or hidden wall stash.
Entity spawn_anchor_carrier(Registry& reg, const World& world,
                            const vec3& worldPos, const SubVoxelAnchor& anchor,
                            LayerId layer = 0, bool gateAnchor = true);

// Навес интерактора на сущность (CANON S32 П4б/П4в): ставит Interactable
// строки `id` и обновляет оснащение комнаты (`supply_interact_at`). kNoInteract
// снимает навес. Возвращает `prop` (или entt::null, если сущность мертва).
Entity attach_prop_interact(Registry& reg, Entity prop, InteractId id);

// ГЛАГОЛ ДЕТАЧА для пути восстановления (S20.6 закон 3): тот же единственный
// детач, которым платят валидатор якорей и попадание снаряда, — снимает якорь,
// свапает StaticPropTag → DynamicBodyTag, собирает тело ядра по PropFallMode
// (GpuHandoff — честная смерть всплеском). Импульса нет — вещь просто ложится
// физикой, как труп при пересборке. `bursts` может быть null (headless).
void prop_detach(Registry& reg, Entity prop, EventBus& bus,
                 ParticleBurstQueue* bursts = nullptr, std::uint32_t seed = 0);


// Destroy every StaticPropTag prop on `layer` (terminals, shields, bulbs…).
// Call before reseeding a recycled LayerId slot — same contract as
// despawn_layer_mobs / refresh_floor_containers. NOT keyed on SubVoxelAnchor:
// containers carry an anchor and their own refresh cycle, and keying on the
// anchor wiped every crate at floor arrival (markoaudit-systems.md §1.2).
// [jirnyak.md] §18.
std::uint32_t clear_layer_props(Registry& reg, LayerId layer);

// ---------------------------------------------------------------------------
// ПОСТАНОВКА ВЕЩИ — ТРИ ГЛАГОЛА, ПО ОДНОМУ НА ОТНОШЕНИЕ К ОПОРЕ
// ---------------------------------------------------------------------------
// Решение владельца 2026-11-08: «у модуля должен быть контроль вплоть до
// решить: вот тут такой проп и интерактор — и это должно быть легко доступно
// модулю по желанию». До сегодня родить проп по СВОИМ координатам модуль не
// мог: рождение жило внутри трёх сеялок, которые сами выбирали клетку по
// полосам весов строки этажа, а наружу торчал только `spawn_prop_from_id` —
// дверь, требующая готового `SubVoxelAnchor` и позиции в метрах, то есть всей
// той арифметики поверхностей, которую сеялки держали в себе.
//
// ВЕЩЬ НАЗЫВАЕТ СВОЮ ОПОРУ: КЛЕТКУ И ЕЁ ГРАНЬ. Это единственный параметр
// места у всех трёх глаголов, и он же — то, во что вещь ЗАБИТА: карвом ушла
// опора — вещь падает (S20.2). `face` — упаковка [world/anchor.h]
// `anchor_face_pack(axis, dir)`, нормаль смотрит ОТ опоры К вещи; клетка
// передаётся НЕврапнутой (метры обязаны остаться смежными с клеткой — врап
// здесь родил бы призрак через шов тора; байты якоря врапает сам примитив
// поверхностей).
//
// ОТКАЗ — ЗНАЧЕНИЕ, А НЕ ИСКЛЮЧЕНИЕ: `entt::null` и ни одной сущности. Это и
// есть гейт, которого модуль хочет: назвал клетку мимо своей геометрии —
// получил честный отказ, который можно посчитать, а не вещь, висящую в
// воздухе (S2: «нет опоры — нет вещи»). ПРИЧИН ОТКАЗА ТРИ, и в возврате они
// неразличимы (если модулю понадобится их разводить — это отдельная форма
// возврата и решение владельца):
//   * грань не экспонирована (`columns == 0`) — названная опора не смотрит
//     в сторону вещи;
//   * строка не из таблицы (`!prop_valid`);
//   * материя под гранью НЕ ДЕРЖИТ НАГРУЗКИ (S20.5, `anchor_alive` внутри
//     `spawn_prop_from_id`): рубл и среда экспонированы, но вещь на них не
//     вешается.
//
// ЧЕГО ЗДЕСЬ НЕТ НАМЕРЕННО: свободного `yaw` у настенного и стоящего глагола.
// Поворот ВЫВОДИТСЯ из грани единственным словарём `prop_wall_yaw` выше, и
// второго ответа про ориентацию в дереве быть не должно. У подвеса поворот
// свободен ЧЕСТНО: у лампы нет стены, от которой его выводить, и сеялка
// плафонов уже крутит его хешем.
//
// Все три — ВТОРАЯ ПОЛОВИНА сеялок ниже, не копия: `seed_wall_interactables`,
// `seed_floor_standing_devices` и `seed_ceiling_lights` зовут ровно их, то
// есть полоса весов осталась УДОБСТВОМ (кто и с какой плотностью), а путь
// РОЖДЕНИЯ стал один (решение владельца: «стохастическая полоса становится
// вторым ВЫЗЫВАЮЩИМ того же примитива, а не вторым путём рождения»).

// ЗАПИСЬ ЯКОРЯ ИЗ ЗАПИСИ ПОВЕРХНОСТИ — обратное отображение `anchor_face_uv`
// ([world/anchor.h]: X-грань → (y,z), Y → (x,z), Z → (x,y)). Слой поверхности
// едет по ОСИ грани, представительная колонка (su,sv) — по её тангенсам.
//
// Выставлено наружу для модуля, который считает позицию САМ (авторские метры:
// «лампочка над входом, 0.3 м от фасада, на высоте перемычки») и потому не
// может воспользоваться тремя глаголами ниже. До 2026-11-08 такой модуль
// писал отображение руками — и `khrushi_module.cpp` писал его УСЛОВИЕМ ПО
// БУКВЕ ОСИ (`axis == 0 ? sf.layer : sf.su`), то есть повторял словарь движка
// в форме, которая верна для X/Y и молча неверна для Z.
SubVoxelAnchor anchor_from_surface(const SurfaceFace& sf);

// ПАНЕЛЬ ВИСИТ НА СТЕНЕ. `wallFace` — грань клетки-стены, смотрящая в клетку
// вещи; сама вещь садится по центру этой соседней клетки и сдвигается
// ЗАПОДЛИЧКУ к реальной поверхности стены (лепленая стена не кончается на
// границе клетки — «заподлицо с границей» вешало щиток в воздухе, скрин
// владельца 2026-08-20). Якорь — В КЛЕТКУ СТЕНЫ.
Entity place_prop_on_wall(Registry& reg, const World& world, LayerId layer,
                          int wallCx, int wallCy, int wallCz,
                          std::uint8_t wallFace, PropId id,
                          std::uint8_t animPhase = 0);

// ВЕЩЬ СТОИТ НА ПОЛУ СПИНОЙ К СТЕНЕ. `floorFace` — грань клетки-опоры,
// смотрящая «вверх» (вещь стоит в соседней по этой нормали клетке);
// `backFace` — грань стены за спиной, по ней же выводится поворот. Высота —
// от РЕАЛЬНОЙ поверхности опоры (решётчатый настил даёт просевшую честно),
// плюс полвысоты корпуса из строки props.csv. Якорь — В ПОЛ: вырезали пол
// под койкой — койка падает; стену рядом — стоит дальше.
//
// СТЕНА ЗА СПИНОЙ ОБЯЗАТЕЛЬНА, и это не упущение: не экспонирована — отказ.
// Вещь посреди комнаты («стол в середине зала») выразить нечем намеренно —
// у неё нет ни одного производителя сегодня, а параметр без производителя не
// заводится (тот же закон, по которому в actions.csv нет occupy). Появится
// модуль, который этого хочет, — приедет вместе с ним.
Entity place_prop_standing(Registry& reg, const World& world, LayerId layer,
                           int floorCx, int floorCy, int floorCz,
                           std::uint8_t floorFace, std::uint8_t backFace,
                           PropId id, std::uint8_t animPhase = 0);

// ВЕЩЬ ВИСИТ ПОД ОПОРОЙ, `dropM` метров ниже её реальной грани (подвес —
// шнур лампочки, крюк фонаря). `hangFace` — грань опоры, смотрящая в сторону
// вещи. По касательным осям — ЦЕНТР клетки опоры: форма «по
// представительной колонке» вешала плафон на ту стену, с которой колонка
// делила угол (тот же дефект, что сеялка стен лечила в 2026-08).
Entity place_prop_hanging(Registry& reg, const World& world, LayerId layer,
                          int supCx, int supCy, int supCz,
                          std::uint8_t hangFace, PropId id, float dropM,
                          float yaw = 0.0f, std::uint8_t animPhase = 0);

// ---------------------------------------------------------------------------
// УНИВЕРСАЛЬНЫЙ ГЛАГОЛ — ВЕЩЬ НА ГРАНИ ОПОРЫ ПО ИНДЕКСУ АТОМА (CANON S10/S23)
// ---------------------------------------------------------------------------
// Владелец (2026-11-08): «у модуля должен быть контроль вплоть до: вот этот
// воксель с такими координатами крепится вот тут, вот тут такой проп»;
// 2026-12-01: «ГЕНЕРАТОР ЭТАЖА — редактор, глаголы универсальные; ставить
// буквально в субвоксель по индексу и с ориентацией». Три глагола выше —
// частные позы (на стене, спиной к стене, подвесом); этот — общий: вещь стоит
// на ЛЮБОЙ грани опоры над НАЗВАННОЙ колонкой атомов, повёрнутая как велено.
// Посреди зала, рядами, сеткой — модуль зовёт его в цикле, отдельной системы
// нет.
//
// Законы — те же, что у трёх глаголов (S23):
//   * опора — клетка, её грань (нормаль ОТ опоры К вещи) и колонка (su, sv) по
//     тангенсам грани (`anchor_face_uv`: X → (y,z), Y → (x,z), Z → (x,y));
//     колонка обязана быть экспонирована (`surface_column_at`) — иначе отказ;
//   * высота — от реальной поверхности ЭТОЙ колонки плюс полгабарита вещи
//     вдоль нормали; центр вещи — над центром названного атома;
//   * ГАБАРИТ по атомам: повёрнутая коробка строки props.csv не должна
//     пересекать твердь (`aabb_overlaps_solid` — предикат, которым судит сама
//     физика). Многоклеточная вещь (койка 1.9 м у края клетки) законна, пока
//     соседние клетки свободны; станок в стену — отказ;
//   * якорь — в названную колонку опоры (вырезали опору — вещь падает);
//   * отказ — `entt::null`, а не исключение и не вещь в воздухе.
//
// ОРИЕНТАЦИЯ — ЛЮБАЯ (кватернион `q`, мир; 2026-12-01): вещь на боку, труба
// вдоль стены, панель на потолке. По умолчанию — прямо (тождество). Помощник
// `prop_orient_on_face` даёт частый случай: «верх» вещи — по нормали опоры,
// плюс поворот вокруг неё. Габарит и высота над опорой считаются от ПОВЁРНУТОЙ
// коробки, поэтому вещь на боку садится на опору своим боком.
struct PropPlace {
    int cx = 0, cy = 0, cz = 0;          // клетка опоры (НЕврапнутая)
    std::uint8_t face = 0;               // грань опоры: нормаль от опоры к вещи
    std::uint8_t su = 3, sv = 3;         // колонка атомов грани (0..7)
    quat q{};                            // ориентация вещи в мире
};

// Поворот, у которого локальный «верх» (+Z модели) смотрит по нормали грани
// `face` (от опоры к вещи), и вокруг этой нормали — ещё `spin` радиан. Пол:
// это просто рысканье; стена: вещь «растёт» из стены; потолок: вверх ногами.
quat prop_orient_on_face(std::uint8_t face, float spin);
Entity place_prop_at(Registry& reg, const World& world, LayerId layer,
                     const PropPlace& at, PropId id,
                     std::uint8_t animPhase = 0);

// ---------------------------------------------------------------------------
// МЕСТО ДЛЯ СТОЯЩЕЙ ВЕЩИ В ОБЪЯВЛЕННОЙ ЗОНЕ
// ---------------------------------------------------------------------------
// Тот же по СМЫСЛУ кандидатный вопрос, что у `seed_floor_standing_devices`
// («есть куда встать, снизу опора, сбоку стена»), заданный не про весь тор, а
// про ОДНУ комнату, которую назвал модуль. Механика, не политика: ЧТО
// поставить и в какой комнате решает строка модуля, здесь только «куда вещь
// физически встанет».
//
// ПО БУКВЕ ВОПРОС СТРОЖЕ, ЧЕМ У СЕЯЛКИ, и это сказано вслух, потому что
// раньше здесь стояло «тот же», а тот же он не был:
//   * клетка вещи — «не забита целиком» (атомы), а не «тип == воздух»
//     (замер: у сеялки этот тест выбрасывал 17 100 клеток квартир из 18 810);
//   * грань опоры и грань стены — ЭКСПОНИРОВАННОСТЬ (`columns > 0`), а не
//     «в соседней клетке есть материя»; сеялка по-прежнему спрашивает второе
//     и потому молча не ставит там, где годная грань была соседней
//     (НАЗВАННЫЙ ДОЛГ: привести сеялки сюда, это сдвинет их счёт);
//   * плюс принадлежность клетки ИМЕННО этой комнате (`room_at`) и проба
//     несущей способности (`anchor_alive`), которых у сеялки нет вовсе.
// Запись называет ОПОРУ, а не клетку вещи, — ровно то, что берёт
// `place_prop_standing`: место скармливается глаголу постановки как есть, без
// шага «а теперь отступи на клетку вверх» на стороне модуля.
struct StandSpot {
    std::int16_t cx = 0, cy = 0, cz = 0; // клетка ПОЛА, НЕврапнутая
    std::uint8_t floorFace = 0;          // её грань «вверх» (вещь — над ней)
    std::uint8_t backFace = 0;           // грань стены за спиной вещи
};

// Сколько мест примитив отдаёт за один обход комнаты. ВСЛУХ, а не молча: это
// потолок на то, сколько вещей модуль может поставить в ОДНУ комнату одним
// запросом, и он выведен из нужды — у самой оснащённой комнаты сегодня четыре
// строки мебели (`kKhrushiFurniture`), восемь даёт двойной запас, а восемь
// u32+запись на стеке не стоят аллокатора при тысячах комнат на этаж.
inline constexpr int kMaxStandSpots = 8;

// До `max` мест в комнате `id` (сверх `kMaxStandSpots` не отдаст), упорядоченных
// ХЕШЕМ (`salt`), а не обходом: «первая годная клетка» парковала бы всю мебель
// этажа в младший угол каждой комнаты и читалась бы решёткой — тот же довод, по
// которому плафон выбирает победителя блока минимумом хеша. Возвращает сколько
// ОТДАНО — то есть `min(нашлось, max, kMaxStandSpots)`, а не «сколько есть»:
// отличить «ровно max» от «больше max» вызывающий не может, и ему это не
// нужно — он просил столько, сколько ему надо. 0 = в комнате негде стоять
// (клетка забита, нет несущей опоры или нет стены).
//
// Клетка обязана принадлежать ИМЕННО этой комнате (`room_at`), а не только
// лежать в её боксе: при пересечении объявлений клетку забирает ПЕРВЫЙ
// объявивший (room.h), и мебель второго иначе уехала бы в чужую зону.
int room_stand_spots(const World& world, const FloorRooms& rooms,
                     std::uint16_t id, std::uint32_t salt, StandSpot* out,
                     int max);

// ГОДИТСЯ ЛИ ВЕЩЬ КОМНАТЕ — ПО ГЛАГОЛУ, А НЕ ПО «ВИДУ» (S12.2, CANON S32 П4б):
// глаголы живут в строке интерактора (`kInteractVerbs`), а не модели.
bool interact_fits_room(InteractId id,
                        std::span<const std::int16_t, kVerbCount> declared);
bool interact_fits_room(InteractId id, const Room& r);

// ---- ФРЕЙМ ПОСТАНОВКИ — чистая геометрия, общая у глаголов постановки и сеялок
// сборщика ([floor_dress.h]). «Пол», «потолок», «стена» — слова фрейма
// гравитации, а не буквы оси (CANON, изотропия).
struct SeedFace {
    int axis = 2;
    int sign = -1;
};

// Что объявленные фреймы РАЗРЕШАЮТ сеялкам этого слоя. Один осевой режим даёт
// по одной грани «пол»/«потолок» и две касательные оси; Zero — шесть и три.
struct SeedFaces {
    SeedFace down[kMaxGravityFrames]; // «пол» — грань ПРОТИВ направления «вверх»
    SeedFace up[kMaxGravityFrames];   // «потолок» — грань ПО направлению «вверх»
    int nDown = 0;
    int nUp = 0;
    bool tangent[3] = {false, false, false}; // оси касательных плоскостей
};

inline SeedFaces seed_faces(const GravityField& g) {
    GravityFrame frames[kMaxGravityFrames];
    const int n = gravity_frames(g, frames);
    SeedFaces s;
    for (int i = 0; i < n; ++i) {
        const GravityFrame& f = frames[i];
        s.down[s.nDown++] = SeedFace{f.axis, -f.upSign};
        s.up[s.nUp++] = SeedFace{f.axis, f.upSign};
        // Касательная плоскость — «горизонталь» фрейма; словарь тангенсов
        // живёт в движке (axis_frame), второй реализации раскладки здесь нет.
        s.tangent[f.tanA] = true;
        s.tangent[f.tanB] = true;
    }
    return s;
}

// Шаг от клетки по ОСИ. Без врапа: `grid.cell()`/`grid.mask()` врапают сами
// (тор), а врап нужен ровно там, где координата едет в МЕТРЫ или в байты
// якоря, — иначе шов рождает призрак на четверть мира.
struct SeedCell {
    int x, y, z;
};
inline SeedCell seed_step(int x, int y, int z, int axis, int d) {
    SeedCell c{x, y, z};
    if (axis == 0) c.x += d;
    else if (axis == 1) c.y += d;
    else c.z += d;
    return c;
}

inline bool is_solid_cell(CellType type) { return type != kCellAir; }

// ОБЩИЕ СЕЯЛКИ (настенные, напольные устройства, потолочные лампы) — политика
// постановки по полосам строки модуля, работа СБОРЩИКА: [floor_dress.h]
// (2026-12-01, П4 items-as-props: сеялка ставит пару «проп + навесы», а навес
// выше пропа по лестнице S33).

// Collect world positions of active Interactables of `kind` on `layer`.
// Replaces propPass.get_terminal_positions() / get_prop_positions for sim+HUD.
// Prefer interaction_step / find_nearest_interactable in the hot path — this
// helper is for callers that still need a flat list (craft proximity, HUD).
std::uint32_t collect_interactable_positions(const Registry& reg, LayerId layer,
                                             Interactable::Kind kind,
                                             std::vector<vec3>& out);


// Немедленный перевод якорного пропа в живое тело рагдолл-ядра тем же
// законом, что отрыв карвом. Для RagdollRoll-строк расстановки: канон S3 —
// «катается, толкается», путь создания не меняет физику (владелец
// 2026-08-22: prop ball ≡ spawn_ball).
void prop_make_dynamic(Registry& reg, Entity prop, EventBus& bus);

// ГЛАГОЛ ЯКОРЕНИЯ (CANON S20.3): поставить связь — одна операция, доступная
// генерации И геймплею (крюк, сцепка, подвес, прицепить проп к пропу).
// Связь — линк-сущность (разруб = destroy); мировая сторона несёт ЕДИНУЮ
// запись якоря, и точка солвера ВЫВОДИТСЯ из неё здесь же — двум половинкам
// («vec3 для солвера + запись для пробы») больше нечем разойтись: писатель
// один. Снять — link_detach (будит стороны).
Entity link_attach_world(Registry& reg, Entity body, const vec3& anchorA,
                         const SubVoxelAnchor& a, float restLen, bool rope);
Entity link_attach(Registry& reg, Entity a, Entity b, const vec3& anchorA,
                   const vec3& anchorB, float restLen, bool rope);
void link_detach(Registry& reg, Entity link);

// ЖНЕЦ СВЯЗЕЙ — ОДНО правило смерти носителя (S20.3; раньше швов было три:
// CarriedBy чистил rigid-степ, линки молча вырождались в солвере и ТЕКЛИ
// при выгрузке этажа — у линк-сущности нет Transform, слоевые свипы её не
// видели, — сегменты чистил только сейв). Раз в тик: линк с умершей
// непустой стороной уничтожается (живая сторона разбужена), сегмент с
// умершим корнем уничтожается. Выгрузка этажа закрыта ПО ПОСТРОЕНИЮ:
// стороны несут Transform и умирают слоевым свипом — их связи умирают
// следующим тиком здесь. CarriedBy остаётся в rigid-степе (кинематика
// несомого решается там же тем же тиком). Возвращает число прибранного.
std::uint32_t attachment_reaper_step(Registry& reg);

// `source` — стрелявший; `world` + `dirtyCells` (опц.) — куда льётся наполнение
// разбитых сосудов (`pour_matter`); `outBurstProp` (опц.) — если сбит
// взрывчатый проп (`prop_blast_eq_g > 0`), вызывающий на ступени тел (L7) сам
// решает детонацию и добивание без нарушения лестницы S33 снизу вверх.
bool check_projectile_prop_hits(Registry& reg, LayerId layer, const vec3& projPos,
                                const vec3& projVel,
                                float projHitRadius, EventBus& bus,
                                ParticleBurstQueue* bursts = nullptr,
                                std::uint32_t seed = 0,
                                Entity source = entt::null,
                                World* world = nullptr,
                                std::vector<std::uint32_t>* dirtyCells = nullptr,
                                Entity* outBurstProp = nullptr);

// ОДНА ДВЕРЬ УНИЧТОЖЕНИЯ ПРОПА ДЛЯ ВСЕХ (CANON S16/S32, «всё — материя»):
// лампа, антураж, бочка кислоты, кровавый сгусток, взорванная граната/бочка.
// Публикует `PropDetached`, снимает запас интерактора с комнаты, сыпет черепки
// оболочки (`Shard`/`Dust`), выливает жидкое/газообразное наполнение (`prop_fill_atoms`
// не-взрывного `fillMatId`) в автомат (`pour_matter`) и уничтожает сущность.
void destroy_prop(Registry& reg, World* world, Entity prop,
                  const vec3& impulse, EventBus& bus,
                  ParticleBurstQueue* bursts,
                  std::vector<std::uint32_t>* dirtyCells,
                  std::uint32_t seed);

// Validate SubVoxelAnchor props against MacroGrid after geometry mutation.
// `dirtyCells` is CarveResult::dirtyCells / DoorSet::dirtyCells /
// судейские dirty — flat macro_index keys (uint32), NOT a packed xyz64.
// Returns how many props detached (StaticPropTag → DynamicBodyTag) so the
// caller can rebuild the static PropPass skin. [jirnyak.md] §18.
// `layer` — СЛОЙ ПИСАТЕЛЯ (S20.4: слой — часть ключа dirty-вопроса):
// пробы идут против `world` этого слоя, и якоря чужих резидентных этажей с
// совпавшим macro_index не трогаются — прежний бесслойный проход ронял
// проп этажа B карвом этажа A. Пропы идут через персистентные AnchorBins
// (точные бакеты dirty-клеток), не полным view (§59.2-семья).
// Optional `bursts`: the shared particle queue ([game/particles.h]). A
// GpuHandoff prop shatters into it instead of vanishing silently — pass it
// and the mode finally does what its name says.
// `world` — МИР-ПИСАТЕЛЬ, `matterDirty` (опц.) — долг пролива: сорванный
// GpuHandoff-сосуд (сгусток крови) уходит ОДНОЙ дверью уничтожения и льёт
// наполнение в автомат, задетые клетки — сюда (вызывающий платит их строкой
// `GeomWriter::Excretion`: текучее в воздух, якорям ничего не должно, — значит
// пролив не может снова позвать эту функцию). Без вектора наполнение не льётся.
std::uint32_t anchor_validate_step(Registry& reg, World& world,
                                   LayerId layer, EventBus& bus,
                                   const std::vector<std::uint32_t>& dirtyCells,
                                   ParticleBurstQueue* bursts = nullptr,
                                   std::uint32_t seed = 0,
                                   std::vector<std::uint32_t>* matterDirty = nullptr);


// prop_ragdoll_step УМЕР (инкремент 6 рагдолл-эпика, 2026-08-21): сорванный
// проп — тело рагдолл-ядра (rigid_body_step в src/sim/rigid.cpp), гашение,
// качение и сон живут там; отдельная косметика вращения не существует.

// ── Многосегментное тело (инкременты 8 и 11 рагдолл-эпика) ──────────────────
// Плоть — контактная пара живого тела: мяса упругости нет (звона не бывает),
// хват высокий — это одежда и кожа. Живёт здесь, потому что и смерть
// (combat.cpp), и загрузка сейва (save.cpp) собирают тело ОДНИМИ числами.
inline constexpr float kFleshRestitution = 0.05f;
inline constexpr float kFleshFriction = 0.8f;

// Сегмент чужого корня: сущность-сегмент И сущность-линк несут этот маркер,
// чтобы уборка корня (ребилд трупов при загрузке этажа) забирала всё тело.
struct BodySegment {
    Entity root = entt::null;
};

// Развернуть КОРЕНЬ в составное тело по строкам data/prop_forms.csv
// ([prop_form_table.h] — форма это ДАННЫЕ, решение владельца 2026-08-21).
// Первая строка формы пересобирает САМ корень (на нём остаются
// Container/Interactable/Corpse и сейв-идентичность), остальные рождают
// сегменты-сущности и связи. Ядро агностично: N тел + M линков, слово «труп»
// знает только вызывающий. Габариты и массы — доли `bodyHalf` и `totalKg`
// (S11: масштабируется телом, а не назначается). Сегменты наследуют скорость
// и тинт корня. `restitution`/`friction` — контактная пара материала тела
// (плоть у трупа). Возвращает число созданных сущностей (сегменты + линки).
//
// Раскладка — поза покоя формы ([game/body_pose.h], CANON S28.3) в КАДРЕ
// тела: `gf` — фрейм гравитации этажа (тот же, что у ходьбы,
// `steer_frame_of`), `look` — взгляд тела (нулевой — перёд по оси `tanA`
// фрейма). Мировых осей сборка не знает.
std::uint32_t spawn_form_segments(Registry& reg, Entity root, FormId form,
                                  vec3 bodyHalf, float totalKg,
                                  float restitution, float friction,
                                  const GravityFrame& gf, vec3 look);

// Убрать сегменты и линки, чьи корни в списке (вызвать ДО destroy корней).
void destroy_body_segments(Registry& reg, const std::vector<Entity>& roots);

// ── Переноска (инкремент 9) ─────────────────────────────────────────────────
// Один путь на всех носителей (S7: игрок = NPC): взять ближайшее тело в руки
// (CarriedBy — кинематика в ядре) и бросить с наследованием скорости носителя.
// `forward` — направление взгляда носителя (game знает камеру, ядро — нет).
// carry_nearest_body возвращает взятое тело или entt::null.
// ПРОП ЗАНИМАЕТ РУКУ (two-hands.md, эмерджентность владельца): freeHands —
// битмаска свободных рук носителя (bit0 = ЛКМ, bit1 = ПКМ), выводит КАЛЛЕР
// (свободна = ни экипировки, ни несомого; ядро Equipped не знает).
// 0 = обе заняты, взять нечем — отказ. Берёт младшей свободной.
Entity carry_nearest_body(Registry& reg, Entity carrier, const vec3& forward,
                          float reachM, std::uint8_t freeHands = 0x3);

// Бросить несомое: снять CarriedBy и добавить бросок `throwSpeed` вдоль
// `forward` поверх унаследованной скорости носителя. hand: 0/1 — только
// этой руки (кнопка руки бросает своё), -1 — всё (консольная команда).
// Возвращает число брошенных тел.
std::uint32_t drop_carried(Registry& reg, Entity carrier, const vec3& forward,
                           float throwSpeed, int hand = -1);

} // namespace giga::game
