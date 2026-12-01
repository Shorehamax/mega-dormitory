#include "mega/world.hpp"
#include <algorithm>
#include <cmath>

namespace mega {
std::vector<ClearanceEntry> World::inspectStructuralWork(Id id) const {
  const auto &work = structuralWorks.at(id);
  std::vector<ClearanceEntry> entries;
  bool whole = work.kind == StructuralKind::RemoveFloor || work.kind == StructuralKind::RestoreFloor;
  bool recovery = work.kind == StructuralKind::RepairStructure;
  bool slab = work.kind == StructuralKind::CutSlab || work.kind == StructuralKind::FillSlab ||
              (recovery && work.wall == none);
  bool fitOut = (slab && !recovery) || work.kind == StructuralKind::Partition;
  auto add = [&](ClearanceKind kind, Id subject, Vec3 where, bool required = false) {
    entries.push_back({kind, subject, where, required});
  };
  int first = work.transport == none ? work.floor : roads[work.transport].from;
  int last = work.transport == none ? work.floor : roads[work.transport].to;
  for (int floor = first; floor <= last; ++floor) {
    float y = floor * 3.f;
    auto level = layout(floor);
    std::vector<Obstacle> footprint;
    if (whole)
      footprint.push_back({{-level.halfWidth(), y, -level.halfDepth()},
                           {level.halfWidth(), y + 2.7f, level.halfDepth()}});
    else if (work.wall != none)
      footprint = wallSegments(interiorWalls[work.wall]);
    else if (work.transport != none) {
      const auto &road = roads[work.transport];
      float z = road.kind == RoadKind::Ramp ? road.pos.z + road.length / 2 : road.pos.z;
      footprint.push_back(orientedObstacle({road.pos.x, y + 1.35f, z},
                                           {road.width, 2.7f, road.length}, 0));
    } else {
      const auto &cut = work.opening;
      footprint.push_back({{cut.x0, y, cut.z0}, {cut.x1, y + 2.7f, cut.z1}});
    }
    auto clearance = footprint;
    if (slab) {
      clearance.front().min = clearance.front().min - Vec3{.12f, 0, .12f};
      clearance.front().max = clearance.front().max + Vec3{.12f, 0, .12f};
    }
    auto property = footprint;
    if (slab) {
      property.front().min = property.front().min - Vec3{.65f, 0, .65f};
      property.front().max = property.front().max + Vec3{.65f, 0, .65f};
    }
    auto touches = [&](const Obstacle &object) {
      return std::any_of(property.begin(), property.end(), [&](const Obstacle &plot) {
        return obstacleSeparation(plot, object) < .08f;
      });
    };
    auto inside = [&](Vec3 p, float radius, float height) {
      return std::any_of(clearance.begin(), clearance.end(), [&](const Obstacle &plot) {
        return overlaps(p, plot, radius, height);
      });
    };
    if (auto local = floorHomes.find(floor); local != floorHomes.end())
      for (Id home : local->second)
        if (housing[home].active && (whole || touches(bedPlot(homePosition(home)))))
          add(ClearanceKind::Bed, home, homePosition(home), whole || fitOut);
    if (auto local = floorFacilities.find(floor); local != floorFacilities.end())
      for (Id facility : local->second) {
        const auto &f = facilities[facility];
        if (f.demolished || (!whole && !touches(facilityPlot(f.pos))))
          continue;
        if (work.transport != none && roads[work.transport].facility == facility)
          continue;
        add(ClearanceKind::Facility, facility, f.pos, whole || fitOut);
        if (auto lease = leasedWorkspaces.find(facility); lease != leasedWorkspaces.end())
          add(ClearanceKind::Workspace, lease->second, f.pos, whole);
        if (f.kind == FacilityKind::Locker)
          for (const auto &lease : storageLeases)
            if (lease.facility == facility && !lease.released)
              add(ClearanceKind::Locker, lease.id, storagePosition(lease.id), whole);
      }
    for (const auto &wall : interiorWalls)
      if (wall.active && wall.floor == floor) {
        auto parts = wallSegments(wall);
        if (whole || wall.id == work.wall || wall.id == work.replacesWall ||
            std::any_of(parts.begin(), parts.end(), touches))
          add(ClearanceKind::Wall, wall.id, (wall.a + wall.b) * .5f, whole);
      }
    for (const auto &job : housingWorks)
      if (job.floor == floor && job.state != ProjectState::Completed &&
          (whole || (job.kind == HousingWorkKind::BuildBed && touches(bedPlot(job.site)))))
        add(ClearanceKind::HousingWork, job.id, job.site, whole || fitOut);
    for (const auto &job : projects) {
      const auto &f = facilities[job.facility];
      if (f.floor == floor && job.state != ProjectState::Completed &&
          (whole || touches(facilityPlot(f.pos))))
        add(ClearanceKind::FacilityWork, job.id, f.pos, whole);
    }
    for (const auto &expansion : expansions)
      if (expansion.floor == floor && !expansion.complete &&
          (whole || inside(expansion.site, 2, 1.75f)))
        add(ClearanceKind::Expansion, expansion.id, expansion.site, whole || slab);
    for (const auto &other : structuralWorks)
      if (other.id != work.id && other.floor == floor && other.state != StructuralState::Completed &&
          other.state != StructuralState::Cancelled && (whole || inside(other.site, .5f, 1.75f)))
        add(ClearanceKind::StructuralWork, other.id, other.site, whole);
    for (const auto &r : residents) {
      if (!r.alive || !r.present)
        continue;
      Vec3 here = position(r.id);
      if (whole ? (std::abs(here.y - y) < 2.5f && r.ladder < 0 && !climbing(r.id) &&
                   r.lift == none && r.ambulance == none)
                : inside(here, .29f, 1.75f))
        add(ClearanceKind::Resident, r.id, here, whole || fitOut || recovery);
      bool endsHere = !r.route.empty() && std::abs(r.route.back().p.y - y) < .1f;
      if ((whole && endsHere) || routeCrossesGeometry(r, floor, footprint))
        add(ClearanceKind::Walking, r.id, r.route.back().p, whole && endsHere);
    }
    for (const auto &item : items)
      if (!item.consumed && item.carrier == none && item.id != work.material &&
          (whole ? std::abs(item.pos.y - y) < .2f
                 : item.storedAt == none && inside(item.pos, .1f, .25f)))
        add(ClearanceKind::Belonging, item.id, item.pos, whole || fitOut || recovery);
    for (const auto &body : remains)
      if (!body.lost && !body.cremated && body.carrier == none &&
          (whole ? std::abs(body.pos.y - y) < 2.5f
                 : body.storage == none && body.lift == none && body.ambulance == none &&
                       inside(body.pos, .45f, .4f)))
        add(ClearanceKind::Remains, body.resident, body.pos, whole || fitOut || recovery);
    for (const auto &vehicle : vehicles) {
      if (std::abs(vehicle.pos.y - y) >= 1.8f)
        continue;
      auto shape = orientedObstacle(vehicle.pos, {vehicleWidth(vehicle.id), 1.8f,
                                                  vehicleLength(vehicle.id)}, vehicle.yaw);
      if (whole ? std::abs(vehicle.pos.x) <= level.halfWidth() &&
                      std::abs(vehicle.pos.z) <= level.halfDepth()
                : std::any_of(clearance.begin(), clearance.end(), [&](const Obstacle &plot) {
                    return obstacleSeparation(plot, shape) < .08f;
                  }))
        add(ClearanceKind::Vehicle, vehicle.id, vehicle.pos, whole || fitOut || recovery);
    }
    if (floor == 0)
      add(ClearanceKind::Exit, none, level.entrance());
    for (int ladder = 0; ladder < level.ladderCount(); ++ladder)
      add(ClearanceKind::Ladder, ladder, level.landing(ladder, y));
    for (const auto &lift : lifts) {
      const auto &f = facilities[lift.facility];
      if (std::find(f.stops.begin(), f.stops.end(), floor) != f.stops.end())
        add(ClearanceKind::Lift, lift.id, liftDoor(floor));
    }
    for (const auto &road : roads)
      if ((road.active || road.id == work.transport) && floor >= road.from && floor <= road.to)
        add(ClearanceKind::Road, road.id, {road.pos.x, y, road.pos.z}, whole);
    if (whole) {
      std::set<Id> trips;
      for (const auto &[resident, journey] : liftJourneys)
        if (journey.destination == floor || std::abs(position(resident).y - y) < .2f)
          trips.insert(resident);
      for (const auto &lift : lifts) {
        for (const auto &call : lift.calls)
          if (call.from == floor || call.to == floor)
            trips.insert(call.resident);
        for (const auto &passenger : lift.passengers)
          if (passenger.destination == floor)
            trips.insert(passenger.resident);
      }
      for (Id resident : trips)
        add(ClearanceKind::LiftTrip, resident, liftDoor(floor), true);
    }
  }
  auto addDebris = [&](Id debris) {
    if (debris == none || items[debris].consumed ||
        std::any_of(entries.begin(), entries.end(), [&](const auto &entry) {
          return entry.kind == ClearanceKind::Belonging && entry.id == debris;
        }))
      return;
    const auto &item = items[debris];
    add(ClearanceKind::Belonging, debris,
        item.carrier == none ? item.pos : position(item.carrier), true);
  };
  addDebris(structuralDebris(id));
  if (whole)
    for (const auto &[section, debris] : floorPlans[work.floor].slabDebris)
      addDebris(debris);
  return entries;
}
} // namespace mega
