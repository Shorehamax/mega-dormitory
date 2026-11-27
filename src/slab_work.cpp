#include "mega/world.hpp"
#include <algorithm>
#include <cmath>

namespace mega {
namespace {
constexpr std::size_t maxOpenings = 24;
bool validOpening(DeckCut cut) {
  float width = cut.x1 - cut.x0, depth = cut.z1 - cut.z0;
  return std::isfinite(cut.x0) && std::isfinite(cut.x1) &&
         std::isfinite(cut.z0) && std::isfinite(cut.z1) &&
         width >= 2 && width <= 32 && depth >= 2 && depth <= 32;
}
Obstacle slabPlot(int floor, DeckCut cut, float margin = 0) {
  float y = floor * 3.f;
  return {{cut.x0 - margin, y, cut.z0 - margin}, {cut.x1 + margin, y + 2.7f, cut.z1 + margin}};
}
bool pending(const StructuralWork &w) {
  return w.state != StructuralState::Cancelled && w.state != StructuralState::Completed;
}
bool slabWork(const StructuralWork &w) {
  return w.kind == StructuralKind::CutSlab || w.kind == StructuralKind::FillSlab;
}
} // namespace

bool World::slabWorkOverlaps(int floor, const Obstacle &plot) const {
  return std::any_of(structuralWorks.begin(), structuralWorks.end(), [&](const StructuralWork &w) {
    return w.floor == floor && slabWork(w) && pending(w) &&
           w.state != StructuralState::Proposed &&
           obstacleSeparation(plot, slabPlot(floor, w.opening, .3f)) < 0;
  });
}

bool World::routeCrossesSlab(const Resident &r, int floor, DeckCut opening) const {
  auto plot = slabPlot(floor, opening, .3f);
  float y = floor * 3.f;
  for (std::size_t i = 1; i < r.route.size(); ++i) {
    const auto &from = r.route[i - 1], &to = r.route[i];
    if (to.time < time || std::abs(from.p.y - y) > .1f || std::abs(to.p.y - y) > .1f)
      continue;
    Vec3 start = from.time < time ? position(r.id) : from.p;
    if (std::abs(start.y - y) <= .1f &&
        segmentHitsObstacle(start + Vec3{0, .8f, 0}, to.p + Vec3{0, .8f, 0}, plot))
      return true;
  }
  return false;
}

void World::checkSlabWork(const StructuralWork &work, bool completing) {
  int floor = work.floor;
  auto &plan = floorPlans.at(floor);
  if (floor <= 0 || !plan.deck || structuralFloorLocked(floor))
    throw std::runtime_error("structure.error.floor");
  if (!validOpening(work.opening))
    throw std::runtime_error("structure.error.slab_dimensions");
  bool fill = work.kind == StructuralKind::FillSlab;
  auto finishLayout = layout(floor);
  if (fill) {
    if (!std::erase(finishLayout.cuts, work.opening) ||
        std::find(plan.openings.begin(), plan.openings.end(), work.opening) == plan.openings.end())
      throw std::runtime_error("structure.error.changed");
  } else if (plan.openings.size() >= maxOpenings) {
    throw std::runtime_error("structure.error.slab_limit");
  }
  auto plot = slabPlot(floor, work.opening, .65f);
  if (!supportedFootprint(finishLayout, plot, floor))
    throw std::runtime_error("structure.error.unsupported");
  if (!clearPosition(work.site))
    throw std::runtime_error("structure.error.egress");
  for (int i = 0; i < finishLayout.ladderCount(); ++i)
    if (obstacleClearance(finishLayout.landing(i, floor * 3.f), plot) < 3)
      throw std::runtime_error("structure.error.egress");
  for (const auto &p : structuralWorks) {
    if (p.id == work.id || !pending(p))
      continue;
    if (p.transport != none) {
      const auto &road = roads[p.transport];
      if (floor >= road.from && floor <= road.to) {
        DeckCut approach{road.pos.x - road.width / 2 - 1, road.pos.x + road.width / 2 + 1,
                         road.pos.z - (road.kind == RoadKind::Ramp ? 3.f : road.length / 2 + 3),
                         road.pos.z + (road.kind == RoadKind::Ramp ? road.length + 3
                                                                  : road.length / 2 + 3)};
        if (obstacleSeparation(plot, slabPlot(floor, approach)) < 0)
          throw std::runtime_error("structure.error.busy");
      }
    }
    if (p.floor != floor)
      continue;
    if (slabWork(p) && obstacleSeparation(plot, slabPlot(floor, p.opening, .65f)) < 0)
      throw std::runtime_error("structure.error.busy");
    if (!fill && p.kind == StructuralKind::Partition)
      for (const auto &part : wallSegments(interiorWalls[p.wall]))
        if (obstacleSeparation(plot, part) < 0)
          throw std::runtime_error("structure.error.busy");
  }
  for (const auto &road : roads)
    if (road.active && floor >= road.from && floor <= road.to) {
      float half = road.width / 2 + 1;
      float start = road.kind == RoadKind::Ramp ? road.pos.z : road.pos.z - road.length / 2;
      float end = road.kind == RoadKind::Ramp ? start + road.length : road.pos.z + road.length / 2;
      if (obstacleSeparation(plot, slabPlot(floor, {road.pos.x - half, road.pos.x + half,
                                                   start - 3, end + 3})) < 0)
        throw std::runtime_error("structure.error.egress");
    }
  for (const auto &car : lifts) {
    const auto &lift = facilities[car.facility];
    if (std::find(lift.stops.begin(), lift.stops.end(), floor) != lift.stops.end()) {
      auto shaft = facilityPlot({finishLayout.shaftWidth() + .05f, floor * 3.f, 0});
      if (obstacleSeparation(plot, shaft) < 0)
        throw std::runtime_error("structure.error.egress");
    }
  }
  if (auto fi = floorFacilities.find(floor); fi != floorFacilities.end())
    for (Id id : fi->second)
      if (!facilities[id].demolished && obstacleSeparation(plot, facilityPlot(facilities[id].pos)) < 0)
        throw std::runtime_error("structure.error.plot");
  for (const auto &job : housingWorks)
    if (job.floor == floor && job.kind == HousingWorkKind::BuildBed &&
        job.state != ProjectState::Completed && obstacleSeparation(plot, bedPlot(job.site)) < 0)
      throw std::runtime_error("structure.error.busy");
  for (const auto &expansion : expansions)
    if (expansion.floor == floor && !expansion.complete &&
        obstacleClearance(expansion.site, plot) < 2)
      throw std::runtime_error("structure.error.busy");
  for (const auto &obstacle : floorObstacles(floor))
    if (obstacleSeparation(plot, obstacle) < 0)
      throw std::runtime_error("structure.error.plot");
  if (completing)
    checkPlotContents(slabPlot(floor, work.opening, .12f), work.material, true);
  if (fill) {
    checkInteriorEgress(floor, work.site);
    return;
  }

  // Trial geometry shares the same queries as the live world. Never leave it in
  // the floor plan or cached navigation when an exit check fails.
  plan.openings.push_back(work.opening);
  invalidateGeometry(floor);
  try {
    if (!clearPosition(work.site))
      throw std::runtime_error("structure.error.egress");
    checkInteriorEgress(floor, work.site);
    for (int i = 1; i < finishLayout.ladderCount(); ++i)
      floorPath(finishLayout.landing(i, floor * 3.f), finishLayout.landing(0, floor * 3.f), false);
    if (auto homes = floorHomes.find(floor); homes != floorHomes.end())
      for (Id id : homes->second)
        if (housing[id].active)
          checkInteriorEgress(floor, homePosition(id) + Vec3{1.25f, 0, 0});
    if (auto facilitiesHere = floorFacilities.find(floor); facilitiesHere != floorFacilities.end())
      for (Id id : facilitiesHere->second)
        if (!facilities[id].demolished)
          checkInteriorEgress(floor, facilities[id].pos + Vec3{0, 0, 3.2f});
    for (const auto &r : residents) {
      if (!r.alive || !r.present || r.lift != none || r.ambulance != none || climbing(r.id))
        continue;
      Vec3 p = position(r.id);
      if (std::abs(p.y - floor * 3.f) < .1f && !overlaps(p, plot))
        checkInteriorEgress(floor, p);
    }
  } catch (const std::runtime_error &) {
    plan.openings.pop_back();
    invalidateGeometry(floor);
    throw std::runtime_error("structure.error.egress");
  }
  plan.openings.pop_back();
  invalidateGeometry(floor);
}

void World::validateSlabOpenings() const {
  for (int floor = 0; floor < config.floors; ++floor) {
    const auto &plan = floorPlans[floor];
    if (plan.openings.empty())
      continue;
    if (floor <= 0 || config.layoutVersion < 2 || !plan.deck || plan.openings.size() > maxOpenings)
      throw std::runtime_error("Invalid partial slab");
    Layout shape(config.layoutVersion, float(plan.width), float(plan.depth), plan.deck);
    for (DeckCut cut : plan.openings) {
      if (!validOpening(cut) || !supportedFootprint(shape, slabPlot(floor, cut, .65f), floor))
        throw std::runtime_error("Invalid slab opening");
      shape.cuts.push_back(cut);
    }
  }
  for (const auto &work : structuralWorks)
    if (slabWork(work) && (work.floor <= 0 || !validOpening(work.opening) ||
                           work.opening.x0 <= -layout(work.floor).halfWidth() ||
                           work.opening.x1 >= layout(work.floor).halfWidth() ||
                           work.opening.z0 <= -layout(work.floor).halfDepth() ||
                           work.opening.z1 >= layout(work.floor).halfDepth()))
      throw std::runtime_error("Invalid slab work plan");
}
} // namespace mega
