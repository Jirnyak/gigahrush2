#pragma once
#include "world/field.h"
#include "world/field_names.h"
#include "world/gravity.h"
#include "world/mask.h"
#include "world/macro_grid.h"
#include "world/subfield.h"

namespace giga {

struct StainRGB;

class World {
public:
    World() = default;
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    World(World&& o)
        : grid_(std::move(o.grid_)),
          fields_(std::move(o.fields_)),
          subfields_(std::move(o.subfields_)),
          gravity_(std::move(o.gravity_)),
          masks_(std::move(o.masks_)) {
        invalidate_slots();
        o.invalidate_slots();
    }
    World& operator=(World&& o) {
        if (this == &o) return *this;
        grid_ = std::move(o.grid_);
        fields_ = std::move(o.fields_);
        subfields_ = std::move(o.subfields_);
        gravity_ = std::move(o.gravity_);
        masks_ = std::move(o.masks_);
        invalidate_slots();
        o.invalidate_slots();
        return *this;
    }

    MacroGrid& grid() { return grid_; }
    const MacroGrid& grid() const { return grid_; }

    FieldRegistry& fields() { return fields_; }
    const FieldRegistry& fields() const { return fields_; }

    SubFieldRegistry& subfields() { return subfields_; }
    const SubFieldRegistry& subfields() const { return subfields_; }

    GravityField& gravity() { return gravity_; }
    const GravityField& gravity() const { return gravity_; }

    FloorMasks& masks() { return masks_; }
    const FloorMasks& masks() const { return masks_; }

    SubField<CellType>* cached_sub_material() {
        if (slots_.subFieldsCount != subfields_.count()) sync_subfields();
        return slots_.subMat;
    }
    const SubField<CellType>* cached_sub_material() const {
        if (slots_.subFieldsCount == subfields_.count()) return slots_.subMat;
        return subfields_.find<CellType>(kSubMaterialName);
    }
    SubField<CellType>& get_or_create_sub_material() {
        if (slots_.subFieldsCount != subfields_.count()) sync_subfields();
        if (slots_.subMat) return *slots_.subMat;
        SubField<CellType>& ref =
            subfields_.get_or_create<CellType>(kSubMaterialName);
        sync_subfields();
        return ref;
    }
    SubField<StainRGB>* cached_stain() {
        if (slots_.subFieldsCount != subfields_.count()) sync_subfields();
        return slots_.stain;
    }
    const SubField<StainRGB>* cached_stain() const {
        if (slots_.subFieldsCount == subfields_.count()) return slots_.stain;
        return subfields_.find<StainRGB>(kStainFieldName);
    }
    Field<std::uint32_t>* cached_medium_level() {
        if (slots_.fieldsCount != fields_.count()) sync_fields();
        return slots_.medLevel;
    }
    const Field<std::uint32_t>* cached_medium_level() const {
        if (slots_.fieldsCount == fields_.count()) return slots_.medLevel;
        return fields_.find<std::uint32_t>(kMediumLevelField);
    }
    Field<std::uint32_t>& get_or_create_medium_level() {
        if (slots_.fieldsCount != fields_.count()) sync_fields();
        if (slots_.medLevel) return *slots_.medLevel;
        Field<std::uint32_t>& ref =
            fields_.get_or_create<std::uint32_t>(kMediumLevelField);
        sync_fields();
        return ref;
    }
    Field<std::uint8_t>* cached_medium_mobile() {
        if (slots_.fieldsCount != fields_.count()) sync_fields();
        return slots_.medMobile;
    }
    const Field<std::uint8_t>* cached_medium_mobile() const {
        if (slots_.fieldsCount == fields_.count()) return slots_.medMobile;
        return fields_.find<std::uint8_t>(kMediumMobileField);
    }
    Field<std::uint8_t>& get_or_create_medium_mobile() {
        if (slots_.fieldsCount != fields_.count()) sync_fields();
        if (slots_.medMobile) return *slots_.medMobile;
        Field<std::uint8_t>& ref =
            fields_.get_or_create<std::uint8_t>(kMediumMobileField);
        sync_fields();
        return ref;
    }
    Field<std::uint32_t>* cached_medium_harm() {
        if (slots_.fieldsCount != fields_.count()) sync_fields();
        return slots_.medHarm;
    }
    const Field<std::uint32_t>* cached_medium_harm() const {
        if (slots_.fieldsCount == fields_.count()) return slots_.medHarm;
        return fields_.find<std::uint32_t>(kMediumHarmField);
    }
    Field<std::uint32_t>& get_or_create_medium_harm() {
        if (slots_.fieldsCount != fields_.count()) sync_fields();
        if (slots_.medHarm) return *slots_.medHarm;
        Field<std::uint32_t>& ref =
            fields_.get_or_create<std::uint32_t>(kMediumHarmField);
        sync_fields();
        return ref;
    }
    Field<std::uint8_t>* cached_anomaly() {
        if (slots_.fieldsCount != fields_.count()) sync_fields();
        return slots_.anomaly;
    }
    const Field<std::uint8_t>* cached_anomaly() const {
        if (slots_.fieldsCount == fields_.count()) return slots_.anomaly;
        return fields_.find<std::uint8_t>(kAnomalyField);
    }
    Field<std::uint8_t>& get_or_create_anomaly() {
        if (slots_.fieldsCount != fields_.count()) sync_fields();
        if (slots_.anomaly) return *slots_.anomaly;
        Field<std::uint8_t>& ref = fields_.get_or_create<std::uint8_t>(kAnomalyField);
        sync_fields();
        return ref;
    }
    bool has_any_medium_field() {
        if (slots_.fieldsCount != fields_.count()) sync_fields();
        return slots_.medLevel || slots_.medMobile || slots_.medHarm;
    }

private:
    struct FieldSlots {
        std::size_t fieldsCount = 0;
        std::size_t subFieldsCount = 0;
        SubField<CellType>* subMat = nullptr;
        SubField<StainRGB>* stain = nullptr;
        Field<std::uint32_t>* medLevel = nullptr;
        Field<std::uint8_t>* medMobile = nullptr;
        Field<std::uint32_t>* medHarm = nullptr;
        Field<std::uint8_t>* anomaly = nullptr;
    };

    void invalidate_slots() {
        slots_.fieldsCount = ~std::size_t{0};
        slots_.subFieldsCount = ~std::size_t{0};
        slots_.subMat = nullptr;
        slots_.stain = nullptr;
        slots_.medLevel = nullptr;
        slots_.medMobile = nullptr;
        slots_.medHarm = nullptr;
        slots_.anomaly = nullptr;
    }
    void sync_subfields() {
        slots_.subMat = subfields_.find<CellType>(kSubMaterialName);
        slots_.stain = subfields_.find<StainRGB>(kStainFieldName);
        slots_.subFieldsCount = subfields_.count();
    }
    void sync_fields() {
        slots_.medLevel = fields_.find<std::uint32_t>(kMediumLevelField);
        slots_.medMobile = fields_.find<std::uint8_t>(kMediumMobileField);
        slots_.medHarm = fields_.find<std::uint32_t>(kMediumHarmField);
        slots_.anomaly = fields_.find<std::uint8_t>(kAnomalyField);
        slots_.fieldsCount = fields_.count();
    }

    MacroGrid grid_;
    FieldRegistry fields_;
    SubFieldRegistry subfields_;
    GravityField gravity_;
    FloorMasks masks_;
    FieldSlots slots_;
};

} // namespace giga
