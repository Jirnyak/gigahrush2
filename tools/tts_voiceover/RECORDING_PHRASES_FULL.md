# Полный список эмоций и фраз для записи

Генерируется из `recording_phrases.json` (`gen_phrase_sheet.py`). Общие технические требования и порядок работы: `RECORDING_BRIEF_FOR_OWNER.md`.

**Имя файла:** `<эмоция>_<ru|en>_<номер фразы>_t<номер дубля>.wav`, например `shout_ru_2_t1.wav`, `fear_en_3_t2.wav`.
Если сказали не то, что написано, впишите реально сказанное в `transcripts.json` (ключ: имя файла). Иначе текст берётся отсюда.

Дублей: 2 на каждую фразу. Речь 6–9.5 секунд. Фразу можно слегка сократить, если не влезает в 9.5 с.

## Сколько это времени

| Объём | Фраз | Дублей (×2) | Время (примерно) |
|---|---|---|---|
| Минимум: tier 1, фразы №1–2 | 28 | 56 | 45–60 мин |
| Tier 1, все 3 фразы | 42 | 84 | 1.2–1.5 ч |
| Tier 1 + 2, все фразы | 84 | 168 | 3–3.5 ч |
| Всё, включая бонус | 102 | 204 | 4–5 ч |

## ОБЯЗАТЕЛЬНО (tier 1)

### `neutral` — Спокойная усталая речь
*Как играть:* ровно, устало, без нажима, как разговор на кухне. Опорный дубль той же сессии.  
*Нужно для:* AMBIENT, SOCIAL, WORK; все голоса

| № | RU | EN |
|---|---|---|
| 1 | Положили детей поближе к тёплой трубе, а сами до утра на стульях сидим. | We put the kids near the warm pipe, and we're sitting up on chairs till morning. |
| 2 | Опять на лестнице натоптано, хоть бы раз кто тряпку взял. | Mud all over the stairwell again. Would it kill somebody to grab a rag? |
| 3 | Талоны на воду сегодня выдают после смены, не опоздай, а то очередь займут. | They hand out the water tickets after shift today, don't be late or the line will be gone. |

### `shout` — Крик в бою
*Как играть:* громко, резко, с напором из груди, рубленые слова. 70–80% от максимума, микрофон дальше, иначе клиппинг.  
*Нужно для:* COMBAT; liq_m_cmd, wld_m_raspy

| № | RU | EN |
|---|---|---|
| 1 | Оружие на пол, руки за голову! Работает отряд ликвидации, не двигаться! | Weapons down, hands behind your head! Liquidation squad, nobody move! |
| 2 | Прикрывай левый проход, они лезут из вентиляции! Огонь, огонь, не жалей патроны! | Cover the left corridor, they're coming through the vents! Fire, fire, don't spare the rounds! |
| 3 | Назад, назад, назад! Держим дверь, пока не закроют герму! | Fall back, fall back, fall back! Hold the door until they seal the blast gate! |

### `panic` — Паника, тревога Самосбора
*Как играть:* на бегу, запыхавшись, голос срывается вверх, фразы налезают друг на друга. Это не боевой крик, а ужас.  
*Нужно для:* FOG; sci_m_nervous

| № | RU | EN |
|---|---|---|
| 1 | Самосбор! Туман идёт по коридору, все в укрытие, быстрее, быстрее, бегом! | Samosbor! The fog is coming down the corridor, everyone get inside, hurry, run! |
| 2 | Где ключ от гермодвери?! Туман уже под дверью, откройте, ради всего святого, откройте! | Where's the key to the blast door?! The fog is already under it, open up, for God's sake, open up! |
| 3 | Не стойте, бегите на нижний этаж! Кто не успеет, тех уже не вытащить! | Don't just stand there, run to the lower level! Whoever doesn't make it can't be pulled out! |

### `fear` — Страх, нервная дрожь
*Как играть:* неровное быстрое дыхание, голос чуть выше обычного и срывающийся, паузы на вдох посреди фразы.  
*Нужно для:* FEAR; sci_m_nervous

| № | RU | EN |
|---|---|---|
| 1 | Тише ты, они же услышат. Там, за стеной, что-то ходит, слышишь, как скребёт? | Keep it down, they'll hear us. Something's moving behind the wall, can you hear it scratching? |
| 2 | Только не оборачивайся… я клянусь, оно стоит прямо за нами. | Don't turn around… I swear it's standing right behind us. |
| 3 | Свет мигает уже третий раз… мне это не нравится, пойдём отсюда, пожалуйста. | The light's flickered three times already… I don't like this, let's get out of here, please. |

### `pain` — Боль, ранение
*Как играть:* сквозь зубы, напряжённое горло, вдохи и стоны между словами, слова обрываются, голос ломается.  
*Нужно для:* WOUNDED; wld_m_raspy

| № | RU | EN |
|---|---|---|
| 1 | Ай… чёрт… пробило плечо, течёт по рукаву. Дай чем-нибудь перевязать. | Ah… damn… it went through my shoulder, it's running down my sleeve. Get me something to wrap it. |
| 2 | Не трогай, больно… дышать тяжело… помоги мне сесть. | Don't touch it, it hurts… I can barely breathe… help me sit down. |
| 3 | Нога не слушается… кажется, сломал, дальше сам не пойду, не бросай меня тут. | My leg won't move… I think it's broken, I can't go on myself, don't leave me here. |

### `sleepy` — Сонная усталость
*Как играть:* очень медленно, низкая энергия, тон падает к концу фразы, вздохи, слова тянутся.  
*Нужно для:* SLEEP; cit_m_tired

| № | RU | EN |
|---|---|---|
| 1 | Ещё пять минут… глаза слипаются, третьи сутки на ногах, лишь бы до койки дойти. | Five more minutes… my eyes are closing, third day on my feet, I just need to reach my bunk. |
| 2 | Не буди меня раньше гудка, слышишь… я две смены подряд отстоял. | Don't wake me before the horn, you hear… I've stood two shifts in a row. |
| 3 | Тише, пожалуйста… малой только уснул, не греми кружками. | Quiet, please… the kid has only just fallen asleep, don't rattle the mugs. |

### `question` — Вопрос с явным подъёмом
*Как играть:* подозрительно или недоверчиво, **заметный подъём голоса на последнем слове**. Для RU критично: сейчас вопросы звучат как утверждения.  
*Нужно для:* любая реплика, оканчивающаяся на «?»; все голоса

| № | RU | EN |
|---|---|---|
| 1 | Ты правда думаешь, что он вернётся сегодня? | Do you really think he's coming back tonight? |
| 2 | А кто тебе разрешил открывать эту дверь? | And who told you that you could open that door? |
| 3 | Это ты оставил здесь фонарь, или он сам сюда приполз? | Was it you who left the lamp here, or did it crawl over by itself? |

## ЖЕЛАТЕЛЬНО (tier 2)

### `aftermath` — После боя, опустошение
*Как играть:* тихий выдох, дрожь в руках, облегчение пополам с пустотой, медленно, без напора.  
*Нужно для:* AFTER

| № | RU | EN |
|---|---|---|
| 1 | Всё… кажется, ушли. Дай отдышаться, руки до сих пор ходуном ходят. | That's it… I think they're gone. Let me catch my breath, my hands are still shaking. |
| 2 | Живые… и ладно. Сосчитай патроны и давай вернёмся, пока не стемнело. | We're alive… that'll do. Count the rounds and let's head back before it gets dark. |
| 3 | Не думал, что выберемся. Сядь рядом, посидим минуту молча. | Never thought we'd get out. Sit down next to me, let's just sit quietly for a minute. |

### `hunger` — Голод, раздражённое бурчание
*Как играть:* вяло и злобно, бормочешь себе под нос, обрываешь фразы, жалуешься.  
*Нужно для:* HUNGER

| № | RU | EN |
|---|---|---|
| 1 | Опять пустой паёк… крупа да вода, у меня от этого супа уже в глазах двоится. | Another empty ration… grain and water, this soup's making me see double. |
| 2 | Дай хоть корку, я со вчерашнего утра ничего не ел, не жмоться. | Give me at least a crust, I haven't eaten since yesterday morning, don't be stingy. |
| 3 | Живот сводит, а он там тушёнку делит… ну и что, что для своих, мы тоже люди. | My stomach's cramping and he's over there splitting the canned meat… so what if it's for his own, we're people too. |

### `thirst` — Жажда, сухой скрежет
*Как играть:* сухое горло, хрипотца, говоришь экономно и отрывисто, будто каждое слово даётся с трудом.  
*Нужно для:* THIRST

| № | RU | EN |
|---|---|---|
| 1 | Воды бы глоток… в горле всё высохло, язык как наждак. | Just a sip of water… my throat is dry, my tongue feels like sandpaper. |
| 2 | Фляга пустая второй день, фильтр засорился, а до цистерны ещё три этажа. | The canteen's been empty for two days, the filter clogged, and the cistern is three floors away. |
| 3 | Не говори со мной… губы потрескались, каждое слово как наждаком по горлу. | Don't talk to me… my lips are cracked, every word scrapes my throat like sandpaper. |

### `relief` — Облегчение
*Как играть:* выдох, смех сквозь дыхание, голос светлеет, плечи опускаются.  
*Нужно для:* RELIEF

| № | RU | EN |
|---|---|---|
| 1 | Слава богу, дверь выдержала… я уж думал, нам конец. | Thank God the door held… I really thought we were finished. |
| 2 | Дошли! Ты представляешь, дошли, и ни одной царапины. Давай выдохнем. | We made it! Can you believe it, we made it, not a scratch. Let's breathe out. |
| 3 | Свет дали… наконец-то свет, и вода пошла, вот это повезло. | The lights are back… finally, and the water's running too, what luck. |

### `work` — Работа, усилие и ворчание
*Как играть:* с усилием, хрипы и кряхтение между словами, ворчливо, как будто что-то тянешь или крутишь.  
*Нужно для:* WORK

| № | RU | EN |
|---|---|---|
| 1 | Ну давай, ещё раз… навались плечом, эту задвижку лет десять никто не смазывал. | Come on, one more time… put your shoulder into it, nobody's oiled this valve in ten years. |
| 2 | Тяжёлая, зараза… держи с того края, а я подведу вентиль, только не урони. | Heavy damn thing… hold that end, I'll bring the valve around, just don't drop it. |
| 3 | Опять эта панель заклинила… подай ключ на четырнадцать, нет, не тот, вон тот! | This panel's jammed again… pass me the fourteen wrench, no, not that one, that one! |

### `pa` — Объявление по громкой связи
*Как играть:* ровный официальный диктор: холодное спокойствие, чёткая дикция, ритм без эмоций, без вздохов. Для pa_soviet_announcer.  
*Нужно для:* PA; pa_soviet_announcer, pa_metro_dispatcher

| № | RU | EN |
|---|---|---|
| 1 | Внимание жильцам сектора. Объявлена тревога Самосбора. Немедленно пройдите за гермодвери. | Attention all sector residents. Samosbor alert declared. Proceed immediately behind the blast doors. |
| 2 | Граждане пассажиры. Лифтовая шахта третьего пролёта обесточена. Освободите площадку. | Attention passengers. Lift shaft three is de-energized. Clear the landing immediately. |
| 3 | Говорит штаб гражданской обороны. Сохраняйте спокойствие, следуйте указателям к убежищу. | This is civil defense command. Remain calm and follow the signs to the shelter. |

### `hypnotic` — Гипнотический шёпот-речитатив
*Как играть:* очень тихо, мягко и медленно, почти напевно, но **с голосом** (не шёпот), как ритуал.  
*Нужно для:* AMBIENT/HIDE у CULTISTS; cul_m_hush

| № | RU | EN |
|---|---|---|
| 1 | Слушай, как гудят стены. Они помнят каждого, кто здесь был. | Listen to how the walls hum. They remember everyone who was ever here. |
| 2 | Склони голову… здесь мел ещё держит старую доброту. | Bow your head… the chalk here still holds the old kindness. |
| 3 | Не бойся тишины, она тоже молится вместе с нами. | Don't fear the silence, it prays along with us. |

## БОНУС (tier 3)

### `whisper` — Настоящий шёпот (необязательно)
*Как играть:* шёпот без голоса. Нужен только как эталон для сравнения с постобработкой.  
*Нужно для:* HIDE

| № | RU | EN |
|---|---|---|
| 1 | Тс-с! Не шевелись, не дыши даже. За дверью стоит, слышишь, как скребёт? | Shh! Don't move, don't even breathe. It's right outside the door, hear it scratching? |
| 2 | Говори тише, стены здесь слышат лучше людей. | Speak softer, the walls here hear better than people do. |
| 3 | Подожди, не дыши… вон, под дверью тень. | Wait, don't breathe… there, a shadow under the door. |

### `threat` — Тихая угроза
*Как играть:* низко, медленно, спокойно, с издёвкой; опасность в паузах, а не в громкости.  
*Нужно для:* SOCIAL у WILD/LIQUIDATORS; wld_m_raspy

| № | RU | EN |
|---|---|---|
| 1 | Ботинки у тебя хорошие… на мой размер как раз. Жалко будет портить. | Nice boots you've got there… look like my size too. Shame to ruin them. |
| 2 | Ты ведь не хочешь, чтобы я повторял? Положи сумку на пол и иди своей дорогой. | You don't want me to repeat myself, do you? Put the bag on the floor and walk away. |
| 3 | Один шаг ближе, и разговор закончится. Я предупредил. | One step closer and the talking is over. Consider yourself warned. |

### `command` — Командный голос, штабной стаккато
*Как играть:* жёстко, чётко, каждое слово отдельно, без эмоций. Для liq_m_cmd.  
*Нужно для:* COMBAT/FOG (штаб); liq_m_cmd

| № | RU | EN |
|---|---|---|
| 1 | Отряд, слушай приказ! Первая группа на левый фланг, вторая прикрывает, связь каждые пять минут. | Squad, listen up! First team to the left flank, second covers, radio check every five minutes. |
| 2 | Без самодеятельности. Идём по одному, интервал три метра, пока я не скажу иначе. | No improvising. We move single file, three meters apart, until I say otherwise. |
| 3 | Проверить сектор, доложить обстановку. Выполнять. | Check the sector, report back. Carry out. |
