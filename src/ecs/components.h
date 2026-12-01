// Engine-core ECS components.
//
// These are the *universal* components the core needs to move things and view
// the world. They are all POD. A game adds its own components (health, faction,
// inventory) alongside these without touching the engine.
//
// Design pillar: the camera and the controller are components you attach to any
// entity. The "player" is not special — it is simply the entity that currently
// owns a CameraTag and a Controller. Hand those components to a bird, a bullet,
// or a debug free-cam and it just works.
#pragma once
#include <cstdint>

#include "core/math.h"
#include "ecs/mesh_catalog.h" // номер меша — поле части тела (И5)
#include "ecs/registry.h" // Entity — JointLink ссылается на тела
#include "world/level_stack.h"

namespace giga {

// Position in world units, plus which level-stack layer (W) the entity is on.
struct Transform {
    vec3 pos{0, 0, 0};
    LayerId layer = 0;
};

struct Velocity {
    vec3 v{0, 0, 0};
};

// Axis-aligned bounding box, expressed as half-extents around Transform::pos.
struct AABB {
    vec3 half{0.4f, 0.4f, 0.9f};
};

// Mass in kilograms — THE universal physical context (owner, 2026-08-02). One
// number, two laws everywhere: E = m*v^2/2 and p = m*v. Fall damage, a thrown
// prop's punch, knockback and a ragdoll's swing are all the same arithmetic over
// this one component — never a per-system constant.
//
// FILLED FROM ONE UNIT. Every content table spells mass as `mass_g`, whole GRAMS
// in a uint32 — mobs.csv, props.csv and items.csv alike (2026-08-07; before that
// props meant grams and mobs meant kg x10 in the same 16 bits, which capped a
// prop at 65.5 kg while mob rows already carried 900). An NPC body comes from its
// stature via `body_mass_kg`. (Массы обломков в коде НЕТ — закон «плотность
// × 0.25³» вернётся с эпиком цельных кусков-пропов; аудит 2026-08-25.)
//
// A BODY'S MASS INCLUDES WHAT IT CARRIES. `encumbrance_step` ([encumbrance.h])
// recomputes body + inventory, which is why a loaded fall hurts more and a loaded
// body is shifted less — through these two laws, with neither law changed.
struct Mass {
    float kg = 70.0f;
};

// The physics system's impact report: the collision speed the sweep KILLED this
// step (m/s over the axes that hit). Written by physics_step whenever it zeroes
// velocity components above a small threshold; consumed and REMOVED by the game
// layer's impact law (damage = k * m * v^2 / 2 over Mass). A POD seam, so L2
// physics never knows what HP is.
struct Impact {
    float speed = 0.0f;
};

// Marks an entity as subject to the layer's gravity field.
struct GravityAffected {
    float scale = 1.0f;   // multiplier on the gravity vector
    bool grounded = false; // set by the physics system each step
};

// Jump parameters + request. Set `wants_jump` from input; the physics system
// consumes it when grounded and applies `impulse` along -gravity.
struct Jump {
    float impulse = 5.0f;
    bool wants_jump = false;
};

// ХОД ПРОТИВ ВЕСА (CANON S30, вторая редакция 2026-11-29). Один закон движения
// относительно гравитации: поперёк тело идёт своей скоростью замысла, по
// гравитации его несёт она сама, а против — скоростью
//     drive · min(1, F / (m·|g|)),
// долей своей силы в своём весе. Масса и тяжесть ЖИВЫЕ (тело + ноша, вектор
// фрейма). Сила берётся у той опоры, что держит вес во время подъёма:
//   legs — не выше шага ноги (атом): ступенька, лестница;
//   grip — на вису: всё, что выше шага, и шаг нава вверх.
// Лестница в N атомов — N подъёмов ногами; стена в N атомов — вис на хвате.
// Ноль силы — тело не поднимается: частный случай закона, а не ветка.
//
// Замысел на тик ставит ПИСАТЕЛЬ ХОДЬБЫ — ведение у жителя, `controller_step` у
// носителя камеры (игрок не особенный). `drive` — та своя скорость, которую он
// записал; `up` — шаг нава вдоль «вверх». Физика гасит их после последнего
// подшага, как `Jump::wants_jump`, поэтому тело без замысла этого тика (отброс,
// толчок) не поднимается.
//
// Ось «вверх» — из вектора гравитации, никогда не из буквы Z (закон изотропии).
struct Climb {
    float legs = 0.0f;       // Н — сила ног против веса
    float grip = 0.0f;       // Н — сила хвата против веса
    float drive = 0.0f;      // м/с — своя скорость замысла на тик; 0 — замысла нет
    float rate = 0.0f;       // ФИЗИКА: м/с подъёма в этом тике; 0 — не поднималось
    bool up = false;         // замысел — шаг нава вдоль «вверх»
    bool hit = false;        // ФИЗИКА: прошлый подшаг ударился в мир по касательной
    bool pressed = false;    // ФИЗИКА: удар — упор (мир съел больше половины хода)
    bool rising = false;     // ФИЗИКА: прошлый подшаг поднимался
    std::uint8_t ledge = 0;  // ФИЗИКА: атомов подъёма до края у этого удара; 0 — края нет
    // ТЕМП ТЕЛА (CANON S30 п.7): множитель своей скорости от состояния тела —
    // одна дверь для всех тел. Пишет игровой слой, читают писатели ходьбы
    // (ведение и ввод носителя камеры); 1 — тело в норме.
    float pace = 1.0f;
    // ДОЛЯ БЕГА (владелец 2026-12-01, как ГигаХрущ 1): какая часть прибавки бега
    // сверх шага телу доступна — запас воды. Пишет игровой слой тем же визитом,
    // что темп; читают писатели ходьбы через одну дверь походки; 1 — без жажды.
    float run = 1.0f;
};

// Attach to the entity that should drive the view. Only one is expected to be
// active; the camera system picks the first it finds.
struct CameraTag {
    float yaw = 0.0f;    // radians, around world +Z (up)
    float pitch = 0.0f;  // radians, clamped to +/- ~89 deg
    float fovY = 1.2f;   // radians
    vec3 eyeOffset{0, 0, 0.7f}; // eye relative to Transform::pos
};

// Attach to make an entity respond to input. The input layer writes movement
// intent here; the controller system turns it into velocity.
struct Controller {
    // Своего числа у ядра НЕТ (владелец 2026-12-01: «игрок = NPC»): скорость
    // пишет игровой слой каждый тик из закона походки — шаг или бег, тот же,
    // что у жителя ([game/guide.h] `gait_speed`). Прежние 6.0 здесь были
    // вторым домом особой скорости игрока.
    float moveSpeed = 0.0f;
    // Movement intent in the entity's local frame (forward/right/up), each in
    // [-1, 1]. Populated by the input layer every frame.
    vec3 wishDir{0, 0, 0};
    bool fly = false; // true = 6DoF free-cam; false = walk + gravity
    bool run = false; // замысел бега от ввода (Shift); шаг — по умолчанию
};

// "Something else owns my motion — physics_step, keep out."
//
// **This closes a real double-integration bug.** `physics_step` iterates
// `<Transform, Velocity>` and integrates everything it finds. Projectiles carry both,
// and `projectile_step` ALSO integrates them — so every shot in the game moved twice per
// tick, at double speed AND double gravity. An audit measured a projectile authored at
// 30 m/s covering 6.000 m in 12 ticks where 3.000 m was intended: ratio exactly 2.00.
//
// A TAG in the core rather than a `Projectile` check inside physics_step, because
// `src/sim` may not include `src/game` ([AGENTS.md] layering). Anything that integrates
// its own motion carries this.
struct SelfIntegrating {};

// "Move me, but let me pass through everything" — debug/console noclip.
//
// physics_step still integrates velocity and wraps the torus for a carrier, but
// skips gravity, jumping and the swept-AABB collision entirely, so the body
// flies through walls instead of backing out of them. A TAG in the core for the
// same layering reason as SelfIntegrating: the console that toggles it lives in
// the game layer, and `src/sim` may not include `src/game`.
struct NoClip {};

// Cosmetic body colour for the render layer. Any entity that also carries a
// Transform + AABB is drawn by the body pass as one lit box, sized to the AABB
// half-extents and tinted by `color`. Purely a render skin: data flows
// sim -> render only, so the sim never reads this — adding or removing it
// changes pixels, never outcomes. The game sets the colour at embody time (e.g.
// by faction). Kept in the core so the render pass depends only on core
// components, never on the game layer.
//
// МОСТ МЕША В ЯДРО (И5б-3, решение владельца 2026-12-01 «полями, не
// компонентами»): `mesh` — номер каталога ([ecs/mesh_catalog.h]), который
// пишет дверь рождения тела из строки пропа или сегмента плана; сборщик тел
// рисует им, а без него (`kMeshNone`) — формой физики (бокс при ContactForm,
// сфера без). Тело с позой частями (`BodyParts`) рисуется частями, не этим.
struct Renderable {
    vec3 color{0.80f, 0.80f, 0.82f};
    std::uint16_t mesh = kMeshNone;
    std::uint16_t layer = 0; // слой атласа вида (И5в: часть трупа), 0 — `color`
};

// AngularVelocity и Rotation (Euler-косметика вращения пропов) УМЕРЛИ
// инкрементом 6 рагдолл-эпика 2026-08-21: вращение — кватернион RigidBody.q
// ниже, интегрируемый rigid_body_step; писателей у пары не осталось, а
// мёртвый API — дефект (S11).

// Импульсный твердотел — универсальное ядро физики пропов
// ([markoaudit/plans/ragdoll.md], решения владельца 2026-08-21: ОДНА модель на
// RagdollRoll и SimpleFall; масштаб — тысячи тел на этаже, поэтому сон —
// главный механизм: спящее тело интегратор пропускает целиком).
//
// Линейное состояние живёт в существующих Transform.pos / Velocity.v, чтобы
// рендер-пути (сборщик тел) и швы (Impact) работали без изменений; здесь —
// ориентация, вращение и контактные параметры. Коллизия — СФЕРА против
// субвокселей (S2: локальный вопрос спрашивает атомы); любая форма — набор
// сфер, один шар — вырожденный случай (инкремент 1).
//
// Носитель ОБЯЗАН также нести SelfIntegrating: rigid_body_step — его
// интегратор, и без тега physics_step (свепт-AABB агентов) двигал бы тело
// вторым разом — та же двойная скорость, что была у снарядов.
//
// Контактные константы (invMass/invInertia/restitution/friction) — ВЫВОДЯТСЯ
// спавнером из материала и габарита (S11): масса = kMatDensity × объём,
// инерция сферы = 0.4·m·r². Ядро таблиц не читает — ест готовые числа.
struct RigidBody {
    quat q{};                    // ориентация (единичный кватернион)
    vec3 w{0.0f, 0.0f, 0.0f};    // угловая скорость, рад/с, мировой фрейм
    float radius = 0.3f;         // коллизионная сфера БЕЗ ContactForm; с ней —
                                 // радиус ограничивающей сферы (брод-фаза)
    float invMass = 1.0f;        // 1/кг
    float invInertia = 1.0f;     // 1/(кг·м²), скаляр (диагональный тензор —
                                 // инкремент 7, если скаляр виден глазами)
    float restitution = 0.3f;    // отскок 0..1 (порог в ядре гасит дребезг)
    float friction = 0.5f;       // Кулон μ — он же раскручивает качение
    std::uint8_t sleepTicks = 0; // подряд тихих тиков с контактом
    bool asleep = false;         // спит: v=w=0, интегратор пропускает;
                                 // будится записью Velocity извне и линком
    bool touchedTick = false;    // ТРАНЗИТ: был контакт с миром в этом тике
                                 // (пишет rigid_body_step, больше никто)
    // ---- ПУЗЫРЬ ПРИСУТСТВИЯ (F1, matwej.md §17.2/§23) ---------------------
    // ВЫНУТ ИЗ СОЛВЕРА решением системы присутствия ([sim/presence.h]): не
    // интегрируется, не даёт пар, его связи мертвы, свип сна его не смотрит.
    // Трансформы, кватернионы, сущности-сегменты и линк-сущности при этом НЕ
    // ТРОГАЮТСЯ — застывание вынимает тело из решателя, а не разбирает его
    // (§17.2: позы не хранит никто, и труп, пересобранный на возврате игрока,
    // лёг бы в ДРУГУЮ позу — трупы перетасовывались бы на глазах).
    //
    // ПОЧЕМУ ОТДЕЛЬНЫЙ БИТ, А НЕ `asleep`. Не потому, что шесть путей
    // пробуждения снимут его (снять его они как раз ОБЯЗАНЫ — §23.1, иначе мир
    // расходится), а потому, что РЕШАТЕЛЬ ОБЯЗАН УМЕТЬ ОТМЕНИТЬ РОВНО ТО, ЧТО
    // СДЕЛАЛ САМ. `asleep` — это ВЫВОД, к которому пришёл солвер (тихо и есть
    // опора); `suspended` — РЕШЕНИЕ, которое принял пузырь. На возврате игрока
    // пузырь обязан оживить только второе: оживи он и первое, осевшая гора
    // трупов, к которой игрок подошёл, снова встала бы в решатель — ровно та
    // цена §64, против которой пузырь и строился. Один бит не несёт двух
    // авторитетов.
    bool suspended = false;
    // Подряд ТИХИХ тиков — БЕЗ требования контакта, в отличие от `sleepTicks`.
    // Ровно эта разница и есть то, что пузырь покупает: на 1000 трупах спящих
    // 9%, а 91% — `quietNoTouch`, то есть тихие тела, чья опора сама спит и
    // потому контакта им никто не выдаёт (§64, rigid.h:41). Порог НЕ НОВЫЙ:
    // kSuspendQuietTicks == kSleepAfter, потому что «сколько тишины надо,
    // чтобы ей поверить» — вопрос, у которого в этом движке ОТВЕТ УЖЕ ЕСТЬ, и
    // второй ответ был бы вторым словарём (§24.4 п.1). Вывод проверен на
    // худшем случае: тело, пролетающее ВЕРШИНУ параболы, держит |v| < kSleepV
    // не дольше 2·kSleepV/g = 10.2 мс = 2 выборок тика при g = 9.81, то есть
    // 32 тика недостижимы для свободного полёта с запасом в 16 раз (даже при
    // гравитации слабее земной в 16 раз).
    std::uint8_t quietTicks = 0;
    // ТРАНЗИТ одного тика: ГОЛОС ЦЕПИ ЗА ЗАСТЫВАНИЕ. Копится решателем пузыря
    // на КОРНЕ союза-поиска (пишет rigid_body_step, больше никто) и за тот же
    // тик транслируется обратно в `suspended` всех членов — отсюда «весь труп
    // разом» (§17.2) выполняется буквально. Вывод формы — у трёх проходов
    // решателя в [sim/rigid.cpp].
    //
    // ЕДЕТ В БАЙТАХ ВЫРАВНИВАНИЯ: 53..55 были чистым паддингом между
    // `quietTicks` и четырёхбайтным `chain`, поэтому поле не стоило НИЧЕГО —
    // `sizeof(RigidBody)` остался 60, и `static_assert` ниже это держит.
    bool suspendVote = false;
    // ТРАНЗИТ: метка связной компоненты графа суставов, 0 — тело вне цепей
    // (пишет rigid_body_step раз на тик, больше никто). Тела ОДНОЙ цепи не
    // сталкиваются друг с другом — §64, вывод у chain_root в rigid.cpp.
    std::uint32_t chain = 0;
};

// РАСКЛАДКА ЗАПИНЕНА, ПОТОМУ ЧТО ЦЕНА ЗДЕСЬ УМНОЖАЕТСЯ НА КАП ТЕЛ.
// 16 (quat) + 12 (vec3 w) + 5×4 (radius/invMass/invInertia/restitution/
// friction) = 48; дальше четыре байта флагов (sleepTicks, asleep, touchedTick,
// suspended) занимают 48..51 — из них ТРИ БЫЛИ ЗАНЯТЫ, а четвёртый был чистым
// БАЙТОМ ВЫРАВНИВАНИЯ, поэтому `suspended` не стоил ни байта; `quietTicks`
// кладётся в 52 и сдвигает `chain` на 56, то есть структура выросла 56 → 60.
// `suspendVote` лёг в 53, то есть в ПАДДИНГ 53..55, который этот сдвиг и
// открыл, — он не стоил ни байта тоже, и свободных байт там осталось два.
// ЦЕНА НАЗВАНА ЧИСЛОМ: 4 Б × 131072 (kMaxBodies, [render/prop_pass.h], 2^17
// с И2 2026-11-26) = 512 КиБ худшего случая против 32 МиБ буферов статьи тел
// там же (исходный + отобранный × 2 кадра), то есть 1.6%. Альтернатива — отдельный компонент-тег — стоила бы пробы разрежённого
// набора НА ТЕЛО В ЧЕТЫРЁХ горячих циклах тика, а `RigidBody` в них уже
// загружен.
static_assert(sizeof(RigidBody) == 60,
              "раскладка RigidBody поехала: вывод выше (48 Б чисел + 4 Б "
              "флагов + 4 Б метки цепи = 56, из них один байт был "
              "выравниванием) стал ложью. Если поле добавлено сознательно — "
              "перепиши ВЫВОД вместе с числом, а не число вместо вывода");
static_assert(alignof(RigidBody) == 4,
              "в RigidBody нет ни одного 8-байтного члена — выравнивание 4; "
              "появился double/указатель — цена структуры выросла на padding, "
              "и это надо увидеть здесь, а не в профиле памяти");

// Форма тела для солвера ([markoaudit/plans/ragdoll.md] фундамент, решения
// владельца 2026-08-21): словарь АВТОРА — сфера и бокс, словарь СОЛВЕРА —
// ТОЛЬКО сфера. Бокс раскладывается при спавне в контактные сферы (8 углов +
// 6 центров граней), жёстко сидящие в теле, — они дают честный момент и
// кувырок, а контактная процедура в ядре остаётся одна.
//
// Компонент РАЗРЕЖЕННЫЙ: нет ContactForm — тело есть одна сфера
// RigidBody.radius в центре (мяч, ноль лишней памяти на тысячах тел).
// 14 = 8 углов + 6 граней бокса — самый жирный примитив словаря.
inline constexpr int kMaxContactSpheres = 14;

struct ContactForm {
    std::uint8_t count = 0;
    vec3 off[kMaxContactSpheres]{};  // офсеты в ФРЕЙМЕ ТЕЛА
    float r[kMaxContactSpheres]{};   // радиусы контактных сфер
};

// ПЕРЕНОСКА ([markoaudit/plans/ragdoll.md] инкремент 9): тело кинематически
// следует за носителем — игрок тащит ящик, НПЦ несёт проп, монстр волочит
// труп (S7: путь один на всех). Физика несомого спит: интеграция, пары и
// контакты пропускаются; позиция = носитель + offset (мировой сдвиг, его
// целит game-слой от взгляда носителя), скорость зеркалит носителя — бросок
// наследует разгон. Линки живут, несомая сторона в них кинематична
// (обратная масса ноль): сегменты трупа волочатся за тащимым корнем.
// Носитель умер/исчез — компонент снимается, тело падает.
struct CarriedBy {
    Entity carrier = entt::null;
    vec3 offset{0.0f, 0.0f, 0.0f};
    // РУКА носителя (two-hands.md, эмерджентность владельца: «проп можно
    // брать, только если свободен один из слотов — и он занимает руку»):
    // 0 = ЛКМ, 1 = ПКМ. Бросок — кнопкой этой руки.
    std::uint8_t hand = 0;
};

// Связь двух твердотел — ОТДЕЛЬНАЯ ЛИНК-СУЩНОСТЬ, не свойство формы
// ([markoaudit/plans/ragdoll.md] фундамент §8, решение владельца 2026-08-21):
// разрубание = destroy линк-сущности, связывание (верёвка, трос, сцепка) =
// create линка между ЛЮБЫМИ двумя телами. Ядро агностично: труп, люстра на
// тросе, два ящика верёвкой — одна механика.
//
// b == entt::null — якорь В МИРЕ: anchorB тогда мировая точка (подвес на
// крюк). rope — линк только ТЯНЕТ (dist > restLen), жёсткая штанга тянет и
// толкает. Решается импульсами в том же солвере, что контакты.
struct JointLink {
    Entity a = entt::null;
    Entity b = entt::null;            // entt::null = мировой якорь
    vec3 anchorA{0.0f, 0.0f, 0.0f};   // фрейм тела a
    vec3 anchorB{0.0f, 0.0f, 0.0f};   // фрейм тела b, либо мировая точка
    float restLen = 0.0f;             // покойная длина, м; 0 = ШАРНИР —
                                      // точки якорей совпадают (CANON S28)
    bool rope = false;                // true: только тянет
};

// ЧАСТИ ЖИВОГО ТЕЛА В ПОЗЕ — то, что рисуется вместо одного бокса (CANON S28.3,
// И2 эпика тел). Пишет ЕДИНСТВЕННЫЙ игровой проход позы
// (`body_parts_step@game/body_pose.h`), рендер только читает: поза —
// производная сим-состояния (взгляд, кадр гравитации, габарит, план тела) и в
// решения симуляции не входит. Живёт в ЯДРЕ по той же причине, что `Renderable`
// и теги пропов: `src/render` не видит `src/game`.
//
// `kMaxBodyParts` — ёмкость, а не число частей: самая длинная форма таблицы
// (`kMaxFormSegs`, генерированная) обязана в неё влезать, и это держит
// `static_assert` в `game/body_pose.cpp` (ядро таблицу форм не видит).
// Позиции — в МИРЕ, рядом с `Transform` тела; торический образ возле камеры
// рендер берёт ОДИН на тело, чтобы части одного тела не разъехались по шву.
//
// НОМЕР МЕША ВМЕСТО ФЛАГА СФЕРЫ (И5б-2, решение владельца 2026-12-01 «мост
// меша в ядро — полями»): часть рисуется мешем каталога
// ([ecs/mesh_catalog.h]) — частью модели своего силуэта или примитивом плана
// (бокс/сфера). Меш вписан в единичный бокс части, поэтому закон экземпляра
// один: центр `pos`, поворот `q`, масштаб `2 * half`.
inline constexpr std::uint8_t kMaxBodyParts = 8;
struct BodyPart {
    vec3 pos{0.0f, 0.0f, 0.0f};
    quat q{};
    vec3 half{0.0f, 0.0f, 0.0f}; // в осях части; у сферы (r, r, r)
    std::uint16_t mesh = kMeshBox;
    std::uint16_t layer = 0;      // слой атласа вида (И5в), 0 — цвет Renderable
};
struct BodyParts {
    std::uint8_t count = 0;
    BodyPart part[kMaxBodyParts]{};
};

// ВИД ТЕЛА — чистая функция alife-записи (CANON S28.8, [markoaudit/plans/
// bodies.md] «Разнообразие вида»): считает его дверь воплощения
// (`appearance_of@game/appearance.h`) из ВХОДОВ записи — пол, возраст,
// фракция, зерно (id записи); производные (силуэт, слои атласа наряда и
// причёски, меш головы) — по строкам data/look_rules.csv. Сейв трупа везёт
// только входы и пересчитывает вид (новая таблица — новый вид, без миграций).
// Читают: проход позы (меши, слои частей) и сборщик тел (зерно, фракция и
// возраст — палитра считается в шейдере, цена ∝ пикселям). В ядре, потому что
// `src/render` не видит `src/game`.
inline constexpr std::uint8_t kNoSilhouette = 0xFFu;
struct Appearance {
    std::uint8_t silhouette = kNoSilhouette; // нет — части рисуются примитивами плана
    // ВХОДЫ записи (их же везёт сейв трупа).
    std::uint8_t sex = 0;       // NpcSex
    std::uint8_t age = 0;       // лет
    std::uint8_t faction = 0;   // номер Faction
    std::uint32_t seed = 0;     // id записи — зерно выбора и палитры
    // ПРОИЗВОДНЫЕ (строки look_rules.csv): слои атласа вида, 1.., 0 — нет.
    std::uint16_t outfitLayer = 0;
    std::uint16_t hairLayer = 0;
    std::uint16_t headMesh = kMeshNone; // вариант головы; нет — меш сегмента
};

// ЗАМКИ ТЕЛА — ситуационные эффекты (владелец 2026-12-01: «частные случаи —
// эффекты, когда не можешь ходить: в капкан попал и т.д.»; «одно на ход, одно на
// действия — два ограничения, не сливать»). Два НЕЗАВИСИМЫХ замка: тело держит,
// пока `tick < until`. Причину кладёт её закон — взгляд на «замирающего»
// (`gaze_lock_step@game/mob_behaviour.h`), завтра капкан или корень паутины;
// несколько причин берут МАКСИМУМ (`lock_until`), а не перетирают друг друга.
// Читают двое: единственный писатель хода (`guide_step` — `MoveLock`) и дверь
// действий (`mob_attack_step` — `ActLock`). Отметка тиком, а не снятием
// компоненты: снятие посреди вида переаллоцирует хранилище.
struct MoveLock {
    std::uint64_t until = 0; // не ходит, пока tick < until
};
struct ActLock {
    std::uint64_t until = 0; // не действует, пока tick < until
};
template <class Lock>
inline void lock_until(Registry& reg, Entity e, std::uint64_t until) {
    Lock& l = reg.get_or_emplace<Lock>(e);
    if (until > l.until) l.until = until;
}
template <class Lock>
inline bool locked_now(const Registry& reg, Entity e, std::uint64_t tick) {
    const Lock* l = reg.try_get<const Lock>(e);
    return l != nullptr && tick < l->until;
}

// Prop render-path filter tags ([jirnyak.md] section 18).
//
// Live in the CORE — not the game layer — for the same reason as CameraTag /
// Renderable: the body collector (src/render/body_instances.h) must filter
// StaticPropTag so static furniture is the mesh pass's static set only, and
// src/render may not include src/game. The
// game attaches these at spawn; on detach it swaps StaticPropTag ->
// DynamicBodyTag without destroying the entity. PropMeshTag marks entities
// that carry a GPU mesh skin payload (the payload itself stays in game).
struct StaticPropTag {};
struct DynamicBodyTag {};
struct PropMeshTag {};

} // namespace giga

// ---- БЛОК КОНТУРА СТРОКИ МИРА ----------------------------------------------
// Это ТОТ файл, про который AGENTS.md говорит «POD components (zero
// behavior/virtual functions)». До 2026-10-01 это требование держалось прозой:
// ни одна компонента не несла утверждения о своей форме, и новая компонента с
// `std::vector` внутри встала бы молча — EnTT хранит её в пуле, пул умножает
// её на число сущностей, и аллокация переехала бы в тик.
//
// Контур ставится ВСЕМ компонентам, включая пустые теги: тег — тоже строка
// мира, и `view<Tag>` ходит по его пулу. Включение и блок стоят внизу, после
// закрытия namespace: `<type_traits>` внутри `namespace giga` уехал бы в наше
// пространство имён, а наверху файла сдвинул бы содержимое на строку.
#include "core/row_law.h"

GIGA_ROW(giga::Transform);
GIGA_ROW(giga::Velocity);
GIGA_ROW(giga::AABB);
GIGA_ROW(giga::Mass);
GIGA_ROW(giga::Impact);
GIGA_ROW(giga::GravityAffected);
GIGA_ROW(giga::Jump);
GIGA_ROW(giga::Climb);
GIGA_ROW(giga::CameraTag);
GIGA_ROW(giga::Controller);
GIGA_ROW(giga::SelfIntegrating);
GIGA_ROW(giga::NoClip);
GIGA_ROW(giga::Renderable);
GIGA_ROW(giga::RigidBody);
GIGA_ROW(giga::ContactForm);
GIGA_ROW(giga::CarriedBy);
GIGA_ROW(giga::JointLink);
GIGA_ROW(giga::BodyPart);
GIGA_ROW(giga::BodyParts);
GIGA_ROW(giga::Appearance);
GIGA_ROW(giga::MoveLock);
GIGA_ROW(giga::ActLock);
GIGA_ROW(giga::StaticPropTag);
GIGA_ROW(giga::DynamicBodyTag);
GIGA_ROW(giga::PropMeshTag);
