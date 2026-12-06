#pragma once
// Lightweight rule-based "AI" audit. It is not a language model: it looks at the
// hardware, Windows settings and runtime state, then applies every safe
// optimization it knows about and reports what it found. Deterministic, offline
// and cheap enough to run on a single click.
#include <string>
#include <vector>

namespace ro::ai_advisor {

struct Finding {
    std::wstring title;
    std::wstring detail;
    bool applied = false;
    bool warning = false;
};

struct AuditReport {
    int checked = 0;
    int applied = 0;
    std::vector<Finding> findings;

    std::wstring summary() const;
};

// Scans the machine. When `apply_safe` is true every safe finding is applied
// immediately (no reboot, fully reversible through the normal undo paths).
AuditReport audit(bool apply_safe);

}  // namespace ro::ai_advisor
