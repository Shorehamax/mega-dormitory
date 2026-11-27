#include "json.hpp"
#include "mega/world.hpp"
#include <cmath>

namespace mega {
using nlohmann::json;
void World::restoreBrowserLifecycle() {
  if (browserArchive.empty() || !lives.empty())
    return;
  auto fail = [] { throw std::runtime_error("import.error.structure"); };
  try {
    auto archive = json::parse(browserArchive, [](int depth, json::parse_event_t, json &) {
      if (depth > 64)
        throw std::runtime_error("import.error.structure");
      return true;
    });
    if (!archive.is_object())
      fail();
    auto numeric = [&](const json &j, double low, double high) {
      if (!j.is_number())
        fail();
      double value = j.get<double>();
      if (!std::isfinite(value) || value < low || value > high)
        fail();
      return value;
    };
    auto integral = [&](const json &j, double low, double high) {
      double value = numeric(j, low, high);
      if (value != std::floor(value))
        fail();
      return value;
    };
    const auto emptyArrays = json::object();
    const auto &arrays = archive.contains("arrays") ? archive.at("arrays") : emptyArrays;
    if (!arrays.is_object())
      fail();
    std::size_t count = 0;
    if (auto found = importReport.find("residents"); found != importReport.end()) {
      if (found->second < 0 || std::uint64_t(found->second) > residents.size())
        fail();
      count = std::size_t(found->second);
    } else if (!arrays.empty()) {
      if (!arrays.begin()->is_array() || arrays.begin()->size() > residents.size())
        fail();
      count = arrays.begin()->size();
    }
    for (const auto &[key, values] : arrays.items()) {
      (void)key;
      if (!values.is_array() || values.size() != count)
        fail();
      for (const auto &value : values)
        numeric(value, -1e15, 1e15);
    }
    double originalTime =
        archive.contains("time") ? numeric(archive["time"], 0, time / 60) : time / 60;
    auto field = [&](const char *key, Id actor, double fallback, double low, double high) {
      auto found = arrays.find(key);
      return found == arrays.end() ? fallback : numeric((*found)[actor], low, high);
    };
    for (Id actor = 0; actor < Id(count); ++actor) {
      auto relative = [&](const char *key) {
        double value = field(key, actor, -1, -1, double(count) - 1);
        if (value != std::floor(value) || value == actor)
          fail();
        return Id(value);
      };
      LifeState life;
      life.born =
          field("born", actor, originalTime - residents[actor].age * 525600., -1e10, originalTime) *
          60;
      life.partner = relative("partner");
      life.mother = relative("mother");
      life.father = relative("father");
      double due = field("pregnant", actor, -1, -1, 1e10);
      if (due < 0 && due != -1)
        fail();
      life.pregnantUntil = due < 0 ? -1 : due * 60;
      life.pregnancyFather = due < 0 ? none : life.partner;
      life.nextConception = time;
      lives.emplace(actor, life);
    }
    if (archive.contains("births"))
      births = std::uint64_t(integral(archive["births"], 0, 1000000000000.));
    if (archive.contains("marriages"))
      partnerships = std::uint64_t(integral(archive["marriages"], 0, 1000000000000.));
    if (archive.contains("params")) {
      const auto &params = archive["params"];
      if (!params.is_object())
        fail();
      if (params.contains("fertility"))
        config.fertility = float(numeric(params["fertility"], 0, 10));
    }
  } catch (const json::exception &) {
    throw std::runtime_error("import.error.structure");
  }
}
} // namespace mega
