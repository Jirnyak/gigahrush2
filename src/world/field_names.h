#pragma once

namespace giga {

inline constexpr const char* kSubMaterialName = "sub_material";
inline constexpr const char* kStainFieldName = "stain";
inline constexpr const char* kMediumLevelField = "medium_level";

// Подвижность — по строке материала (flow>0 || diffusion>0), не по фазе: рыхлое Solid, а течёт
inline constexpr const char* kMediumMobileField = "medium_mobile";

// u32 = (мHP/с << 8) | (канал+1): ноль — безвредно, нулевое поле нового мира не жжёт
inline constexpr const char* kMediumHarmField = "medium_harm";

// u8 = строка anomalies.csv + 1: ноль — клетку не занимает ни одна аномалия
inline constexpr const char* kAnomalyField = "anomaly";

}
