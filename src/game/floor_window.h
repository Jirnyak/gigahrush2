// ОКНО МОДУЛЯ ЭТАЖА — язык игры, которым модуль пишет этаж (владелец
// 2026-11-29: «модуль этажа — как редактор, кодовый, мощный: пишет этаж по
// сути на языке Си дверями, словарями и глаголами игры»; образец — окно
// модуля сквада timaert, `AiSelf`/`AiPult`).
//
// Модуль (src/game/floors/<имя>/) включает из игрового слоя ТОЛЬКО этот
// заголовок, плюс субстрат мира (world/, core/, ecs/, sim/) и свою папку.
// Внутри папки он свободен целиком; снаружи видит ровно то, что перечислено
// ниже. Список закрыт: новое включение здесь расширяет КАЖДЫЙ модуль разом,
// поэтому он закреплён дословно в tools/check_source_rules.cmake и правится
// на виду. Каталога этажей (номера, чужие заявки) в окне нет — заявку номера
// делает шов floor_catalog.cpp по константе манифеста.
//
// Что даёт окно:
//   floor_seam.h   — контракт шва: FloorPlaceCtx (контекст расстановки),
//                    floor_room_owner (сборщика окно НЕ даёт — кольцо, S33);
//                    проём Doorway — в room.h, ходовая клетка floor_standable —
//                    субстрат мира (world/surface.h);
//   floor_spec.h   — строка правил этажа FloorSpec (население, фракции,
//                    полосы устройств, смесь ящиков) и закон глубины;
//   room.h         — двери комнат: room_declare, словарь глаголов комнаты;
//   prop_system.h  — глаголы постановки вещей: на стену, на пол, под опору;
//                    места в комнате; рождение пропа строкой props.csv;
//   mob_spawn.h    — единая дверь рождения моба;
//   fast_travel.h  — след лифтовой решётки, который модуль обязан оставить;
//   antourage.h    — антураж модуля: провода, трубы, полотна.
#pragma once

#include "game/antourage/antourage.h"
#include "game/fast_travel.h"
#include "game/floor_seam.h"
#include "game/floor_spec.h"
#include "game/interact_table.h"
#include "game/light_table.h"
#include "game/mob_spawn.h"
#include "game/prop_light.h"
#include "game/prop_system.h"
#include "game/room.h"
