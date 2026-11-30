#include "mega/world.hpp"
#include <algorithm>
#include <cmath>

namespace mega {
namespace {
constexpr float sectionSize = 8;
constexpr float structuralHeatThreshold = .45f;

bool finitePosition(Vec3 at) {
  return std::isfinite(at.x) && std::isfinite(at.y) && std::isfinite(at.z);
}

std::pair<int, int> sectionAt(Vec3 at) {
  return {int(std::floor(at.x / sectionSize)), int(std::floor(at.z / sectionSize))};
}

DeckCut slabBounds(const Slab &slab) {
  Vec3 low = slab.center - slab.size * .5f, high = slab.center + slab.size * .5f;
  return {low.x, high.x, low.z, high.z};
}

DeckCut intersection(DeckCut a, DeckCut b) {
  return {std::max(a.x0, b.x0), std::min(a.x1, b.x1),
          std::max(a.z0, b.z0), std::min(a.z1, b.z1)};
}

float heatDamage(float exposure, double seconds, float fullHeatSeconds) {
  return (exposure - structuralHeatThreshold) / (1 - structuralHeatThreshold) *
         float(seconds / fullHeatSeconds);
}
} // namespace

StructureCondition structureCondition(float integrity) {
  if (integrity <= 0)
    return StructureCondition::Failed;
  if (integrity <= .4f)
    return StructureCondition::Unsafe;
  if (integrity < 1)
    return StructureCondition::Damaged;
  return StructureCondition::Sound;
}

DeckCut slabSection(int x, int z) {
  float left = x * sectionSize, front = z * sectionSize;
  return {left, left + sectionSize, front, front + sectionSize};
}

bool World::damageSlab(int floor, Vec3 at, float damage) {
  auto &plan = floorPlans.at(floor);
  if (floor == 0 || !finitePosition(at) || !std::isfinite(damage) || damage <= 0 ||
      std::abs(at.y - floor * 3.f) > .25f)
    return false;
  at.y = floor * 3.f;
  if (!layout(floor).supported(at))
    return false;
  auto section = sectionAt(at);
  auto [part, inserted] = plan.slabIntegrity.try_emplace(section, 1.f);
  float before = part->second;
  part->second = std::max(0.f, before - damage);
  if (part->second == before) {
    if (inserted)
      plan.slabIntegrity.erase(part);
    return false;
  }
  auto oldCondition = structureCondition(before);
  auto condition = structureCondition(part->second);
  auto bounds = slabSection(section.first, section.second);
  if (condition == StructureCondition::Failed) {
    invalidateGeometry(floor);
    releaseCollapsedSupport(floor, bounds);
  }
  if (condition != oldCondition &&
      (condition == StructureCondition::Unsafe || condition == StructureCondition::Failed)) {
    replanGeometryRoutes(floor,
                         {{{bounds.x0, at.y, bounds.z0}, {bounds.x1, at.y + 2.7f, bounds.z1}}});
  }
  return true;
}

bool World::damagePartition(Id id, float damage) {
  auto &wall = interiorWalls.at(id);
  if (!wall.active || !std::isfinite(damage) || damage <= 0)
    return false;
  float before = wall.integrity;
  wall.integrity = std::max(0.f, before - damage);
  if (wall.integrity == 0) {
    wall.active = false;
    invalidateGeometry(wall.floor);
  }
  return before != wall.integrity;
}

void World::heatStructure(const Facility &source, float heat, double seconds) {
  if (heat <= structuralHeatThreshold || seconds <= 0)
    return;
  const auto [firstX, firstZ] = sectionAt(source.pos - Vec3{8, 0, 8});
  const auto [lastX, lastZ] = sectionAt(source.pos + Vec3{8, 0, 8});
  for (int floor = std::max(1, source.floor); floor <= source.floor + 1 && floor < config.floors;
       ++floor) {
    const auto level = layout(floor);
    const auto slabs = level.slabs(floor);
    for (int z = firstZ; z <= lastZ; ++z)
      for (int x = firstX; x <= lastX; ++x) {
        const auto section = slabSection(x, z);
        float strongest = 0;
        Vec3 exposed{};
        for (const auto &slab : slabs) {
          auto piece = intersection(section, slabBounds(slab));
          if (piece.x1 - piece.x0 < .05f || piece.z1 - piece.z0 < .05f)
            continue;
          Vec3 fromBelow{std::clamp(source.pos.x, piece.x0 + .02f, piece.x1 - .02f), source.pos.y,
                         std::clamp(source.pos.z, piece.z0 + .02f, piece.z1 - .02f)};
          float exposure = heat * fireHeatBetween(source.pos, fromBelow);
          if (exposure > strongest) {
            strongest = exposure;
            exposed = {fromBelow.x, floor * 3.f, fromBelow.z};
          }
        }
        if (strongest > structuralHeatThreshold)
          damageSlab(floor, exposed, heatDamage(strongest, seconds, 2700));
      }
  }
  for (const auto &wall : interiorWalls) {
    if (!wall.active || wall.floor != source.floor)
      continue;
    float strongest = 0;
    for (const auto &part : wallSegments(wall)) {
      Vec3 nearSide = obstacleLocal(source.pos, part);
      Vec3 half = obstacleHalf(part);
      nearSide.x = std::clamp(nearSide.x, -half.x, half.x);
      nearSide.z = std::clamp(nearSide.z, -half.z, half.z);
      nearSide.y = 0;
      Vec3 target = obstacleWorld(nearSide, part);
      target.y = source.pos.y;
      // The exposed face heats up without requiring the ray to pass through its own wall.
      target = target + normalized(source.pos - target) * .12f;
      strongest = std::max(strongest, heat * fireHeatBetween(source.pos, target));
    }
    if (strongest > structuralHeatThreshold)
      damagePartition(wall.id, heatDamage(strongest, seconds, 2400));
  }
}

void World::structuralLoadTick() {
  struct Load {
    float mass = 0;
    Vec3 point{};
  };
  std::map<int, std::map<std::pair<int, int>, Load>> loads;
  auto add = [&](Vec3 point, float mass) {
    int floor = int(std::round(point.y / 3));
    if (floor <= 0 || floor >= config.floors || std::abs(point.y - floor * 3.f) > .15f ||
        !layout(floor).supported(point))
      return;
    auto &load = loads[floor][sectionAt(point)];
    load.mass += mass;
    load.point = point;
  };
  for (const auto &v : vehicles)
    if (!v.airborne && v.freightLift == none && v.road == none)
      add(v.pos, vehicleMass(v.id));
  for (const auto &shipment : freight) {
    if (shipment.finished() || shipment.readyAt > 0)
      continue;
    const auto &cargo = items[shipment.item];
    if (!cargo.consumed && cargo.carrier == none)
      add(cargo.pos, shipment.remaining() * 2.f);
  }
  for (const auto &[floor, sections] : loads) {
    const auto slabs = layout(floor).slabs(floor);
    for (const auto &[key, load] : sections) {
      auto section = slabSection(key.first, key.second);
      float area = 0;
      for (const auto &slab : slabs) {
        auto part = intersection(section, slabBounds(slab));
        area += std::max(0.f, part.x1 - part.x0) * std::max(0.f, part.z1 - part.z0);
      }
      float capacity = std::max(900.f, area * 120.f);
      // This is the one-minute facility tick. Removing excess load stops new damage.
      if (load.mass > capacity)
        damageSlab(floor, load.point, std::min(.25f, (load.mass / capacity - 1) * .04f));
    }
  }
}

bool World::vehicleSlabImpact(Id id, Vec3 at, float speed) {
  int floor = int(std::round(at.y / 3));
  if (floor <= 0 || floor >= config.floors || std::abs(at.y - floor * 3.f) > .05f || speed <= 7)
    return false;
  float damage = vehicleMass(id) * (speed * speed - 49) / 420000.f;
  return damageSlab(floor, at, damage) && supportHeight(at, at.y + .02f) < at.y - .05f;
}

float World::structuralDangerAt(Vec3 at) const {
  if (!finitePosition(at) || at.y < 1.5f || at.y >= floorPlans.size() * 3.f - 1.5f)
    return 0;
  int floor = int(std::round(at.y / 3));
  const auto &plan = floorPlans[floor];
  if (plan.slabIntegrity.empty() || std::abs(at.y - floor * 3.f) > .25f ||
      std::abs(at.x) >= plan.width / 2.f || std::abs(at.z) >= plan.depth / 2.f)
    return 0;
  auto part = plan.slabIntegrity.find(sectionAt(at));
  if (part == plan.slabIntegrity.end() || structureCondition(part->second) != StructureCondition::Unsafe)
    return 0;
  return .25f;
}

bool World::facilityStructuralHold(Id id) const {
  const auto &f = facilities.at(id);
  const auto &plan = floorPlans[f.floor];
  if (plan.slabIntegrity.empty() || f.kind == FacilityKind::Ramp ||
      f.kind == FacilityKind::FreightLift || f.kind == FacilityKind::Elevator)
    return false;
  auto part = plan.slabIntegrity.find(sectionAt(f.pos));
  return part != plan.slabIntegrity.end() && part->second <= .4f;
}

bool World::homeStructuralHold(Id id) const {
  const auto &home = housing.at(id);
  const auto &plan = floorPlans[home.floor];
  if (plan.slabIntegrity.empty())
    return false;
  Vec3 at = homePosition(id);
  auto part = plan.slabIntegrity.find(sectionAt(at));
  return part != plan.slabIntegrity.end() && part->second <= .4f;
}

void World::validateStructuralIntegrity() const {
  for (std::size_t floor = 0; floor < floorPlans.size(); ++floor) {
    const auto &plan = floorPlans[floor];
    if (plan.slabIntegrity.empty())
      continue;
    if (floor == 0 || !plan.deck)
      throw std::runtime_error("Invalid slab integrity floor");
    Layout level(config.layoutVersion, float(plan.width), float(plan.depth));
    for (const auto &[section, integrity] : plan.slabIntegrity) {
      auto bounds = slabSection(section.first, section.second);
      if (!std::isfinite(integrity) || integrity < 0 || integrity >= 1 ||
          bounds.x0 >= level.halfWidth() || bounds.x1 <= -level.halfWidth() ||
          bounds.z0 >= level.halfDepth() || bounds.z1 <= -level.halfDepth())
        throw std::runtime_error("Invalid slab integrity");
    }
  }
  for (const auto &wall : interiorWalls)
    if (!std::isfinite(wall.integrity) || wall.integrity < 0 || wall.integrity > 1 ||
        (wall.active && wall.integrity == 0))
      throw std::runtime_error("Invalid partition integrity");
}
} // namespace mega
