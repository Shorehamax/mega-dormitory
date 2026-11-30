#include "mega/world.hpp"
#include <algorithm>
#include <cmath>

namespace mega {
namespace {
constexpr float sectionSize = 8;

bool finitePosition(Vec3 at) {
  return std::isfinite(at.x) && std::isfinite(at.y) && std::isfinite(at.z);
}

std::pair<int, int> sectionAt(Vec3 at) {
  return {int(std::floor(at.x / sectionSize)), int(std::floor(at.z / sectionSize))};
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
  if (condition == StructureCondition::Failed)
    invalidateGeometry(floor);
  if (condition != oldCondition &&
      (condition == StructureCondition::Unsafe || condition == StructureCondition::Failed)) {
    auto bounds = slabSection(section.first, section.second);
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
