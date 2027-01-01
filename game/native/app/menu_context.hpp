#pragma once

#include "drivers.hpp"

namespace openbus::app {
// The startup panels can operate before a simulation exists.
struct MenuContext {
  const Content &content;
  const Options &options;
  const DrivingReport &report;
  std::chrono::year_month_day date;
  const Session *preview = nullptr;
  Session *session = nullptr;
  Options *editable = nullptr;
  DrivingReport *editable_report = nullptr;

  MenuContext(const Session &);
  MenuContext(Session &);
  MenuContext(const Content &, Options &, DrivingReport &);
  Options &edit_options() const;
  void message(std::string) const;
  void identify(const Options &) const;
  void rename_card(std::shared_ptr<const DriverCard>) const;
};
} // namespace openbus::app
