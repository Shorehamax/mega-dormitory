#include "mega/world.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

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

Id debrisYard(const World &w, Id worker) {
  Id yard = none;
  float best = 1e10f;
  auto at = w.position(worker);
  for (const auto &f : w.facilities)
    if (f.kind == FacilityKind::Garbage && f.open && !f.demolished &&
        !w.facilityStructuralHold(f.id) && w.dangerAt(f.pos) <= .02f) {
      float distance = length(at - f.pos);
      if (distance < best) {
        yard = f.id;
        best = distance;
      }
    }
  if (yard == none)
    throw std::runtime_error("structure.error.recovery_yard");
  return yard;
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
    Item debris;
    debris.id = Id(items.size());
    debris.kind = ItemKind::Waste;
    debris.owner = dormAccount;
    debris.pos = at;
    items.push_back(debris);
    plan.slabDebris.emplace(section, debris.id);
    startItemFall(debris.id);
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
      if (structureShored(floor, load.point))
        capacity *= 2;
      // This is the one-minute facility tick. Removing excess load stops new damage.
      if (load.mass > capacity)
        damageSlab(floor, load.point, std::min(.25f, (load.mass / capacity - 1) * .04f));
    }
  }
}

bool World::structureShored(int floor, Vec3 at) const {
  auto [x, z] = sectionAt(at);
  auto section = slabSection(x, z);
  return std::any_of(structuralWorks.begin(), structuralWorks.end(), [&](const StructuralWork &p) {
    return p.floor == floor && p.shored() && p.opening == section;
  });
}

Id World::structuralDebris(Id id) const {
  const auto &work = structuralWorks.at(id);
  if (work.kind != StructuralKind::RepairStructure || work.wall != none)
    return none;
  const auto &debris = floorPlans[work.floor].slabDebris;
  auto found = debris.find(sectionAt({work.opening.x0, 0, work.opening.z0}));
  return found != debris.end() && !items[found->second].consumed ? found->second : none;
}

Vec3 World::structuralDebrisDestination(Id worker, Id id) const {
  Id debris = structuralDebris(id);
  if (debris == none || airborneItems.contains(debris))
    throw std::runtime_error("structure.error.recovery_debris");
  const auto &item = items[debris];
  if (item.carrier == none)
    return accessible(item.pos);
  if (item.carrier != worker)
    throw std::runtime_error("structure.error.recovery_debris");
  Id yard = debrisYard(*this, worker);
  return accessible(facilities[yard].pos + Vec3{1.6f, 0, 0});
}

void World::clearStructuralDebris(Id worker, Id id) {
  auto &p = structuralWorks.at(id);
  auto &r = residents.at(worker);
  Id debris = structuralDebris(id);
  if (!p.shored() || p.state != StructuralState::Working || p.team == none || debris == none ||
      !constructionTeams[p.team].members.contains(worker) || !canAttendConstruction(worker, Role::Builder) ||
      r.surrendered || r.activity == Activity::Fighting || r.activity == Activity::Sleeping ||
      r.bodyCarrying != none ||
      (r.carrying != none && r.carrying != debris))
    throw std::runtime_error("structure.error.attend");
  checkStructuralRecovery(p, false);
  Vec3 goal = structuralDebrisDestination(worker, id);
  auto &item = items[debris];
  if (!near(worker, goal, 1.6f) || dangerAt(position(worker)) > .02f ||
      (item.carrier == none && !near(worker, item.pos, 1.8f)))
    throw std::runtime_error("structure.error.recovery_debris");
  if (item.carrier == none) {
    item.carrier = worker;
    r.carrying = debris;
  } else {
    Money wage = r.hourlyWage / 2;
    if (accounts[p.escrow].balance <= wage)
      throw std::runtime_error("structure.error.funds");
    pay(p.escrow, r.account, wage, "structural-debris-haul");
    p.spent += wage;
    item.pos = position(worker);
    item.carrier = r.carrying = none;
    item.consumed = true;
    auto &yard = facilities[debrisYard(*this, worker)];
    yard.waste += std::min(4, std::numeric_limits<int>::max() - yard.waste);
    log("structure.debris_cleared", worker, id);
  }
}

void World::checkStructuralRecovery(const StructuralWork &work, bool completing) {
  const auto &plan = floorPlans.at(work.floor);
  if (!plan.deck || structuralFloorLocked(work.floor) || work.site.y != work.floor * 3.f ||
      !clearPosition(work.site) || dangerAt(work.site) > .02f)
    throw std::runtime_error("structure.error.recovery_access");
  for (const auto &other : structuralWorks) {
    if (other.id == work.id || other.floor != work.floor ||
        other.state == StructuralState::Cancelled || other.state == StructuralState::Completed)
      continue;
    bool otherSlab = (other.kind == StructuralKind::RepairStructure && other.wall == none) ||
                     other.kind == StructuralKind::CutSlab || other.kind == StructuralKind::FillSlab;
    auto overlap = intersection(work.opening, other.opening);
    bool conflict = work.wall == none ? otherSlab && overlap.x0 < overlap.x1 && overlap.z0 < overlap.z1
                                      : other.wall == work.wall || other.replacesWall == work.wall;
    if (conflict)
      throw std::runtime_error("structure.error.busy");
  }
  if (work.wall != none) {
    const auto &wall = interiorWalls.at(work.wall);
    if (wall.floor != work.floor || wall.integrity >= 1 ||
        (!wall.active && wall.integrity != 0))
      throw std::runtime_error("structure.error.changed");
    if (wall.owner != work.payer && work.actor != dormOwner)
      throw std::runtime_error("structure.error.permission");
    for (const auto &segment : wallSegments(wall)) {
      if (fireDangerAt((segment.min + segment.max) * .5f - Vec3{0, 1.35f, 0}) > .02f)
        throw std::runtime_error("structure.error.recovery_access");
      if (completing)
        checkPlotContents(segment, work.material, true);
    }
    if (completing && work.remaining <= .001)
      checkPartition(wall.id, none);
    return;
  }
  auto key = sectionAt({work.opening.x0, 0, work.opening.z0});
  if (work.floor == 0 || slabSection(key.first, key.second) != work.opening ||
      !plan.slabIntegrity.contains(key))
    throw std::runtime_error("structure.error.changed");
  auto cut = work.opening;
  float y = work.floor * 3.f;
  auto plot = Obstacle{{cut.x0, y - .2f, cut.z0}, {cut.x1, y + 2.7f, cut.z1}};
  for (const auto &[fid, incident] : activeFires) {
    const auto &source = facilities[fid];
    if (!fires[incident].contained && (source.floor == work.floor || source.floor + 1 == work.floor) &&
        obstacleClearance({source.pos.x, y, source.pos.z}, plot) < 12)
      throw std::runtime_error("structure.error.recovery_access");
  }
  if (completing) {
    if (structuralDebris(work.id) != none)
      throw std::runtime_error("structure.error.recovery_debris");
    checkPlotContents(plot, work.material, true);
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
  std::set<Id> wreckage;
  for (std::size_t floor = 0; floor < floorPlans.size(); ++floor) {
    const auto &plan = floorPlans[floor];
    if (plan.slabIntegrity.empty() && plan.slabDebris.empty())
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
    for (const auto &[section, item] : plan.slabDebris)
      if (!plan.slabIntegrity.contains(section) || plan.slabIntegrity.at(section) != 0 ||
          item < 0 || std::size_t(item) >= items.size() || items[item].kind != ItemKind::Waste ||
          items[item].owner != dormAccount || !wreckage.insert(item).second)
        throw std::runtime_error("Invalid slab debris");
  }
  for (const auto &wall : interiorWalls)
    if (!std::isfinite(wall.integrity) || wall.integrity < 0 || wall.integrity > 1 ||
        (wall.active && wall.integrity == 0))
      throw std::runtime_error("Invalid partition integrity");
}
} // namespace mega
