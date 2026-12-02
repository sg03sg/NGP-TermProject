#pragma once
#include <cstddef>
#include "BattleInstance.h"

// 스테이지별 전투 맵 데이터 생성
// 인원 수에 따라 방어타워 HP와 공격력을 다르게 적용(타워 배치는 인원과 무관하게 동일)
// 없는 스테이지면 false
bool BuildMapData(MapDataId mapId, size_t playerCount, MapData& out);
