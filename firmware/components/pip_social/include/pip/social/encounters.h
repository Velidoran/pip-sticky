#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The encounter journal (docs/ARCHITECTURE_PLAN.md §4.2). Every companion Pip
// meets is kept as one record; "seen by Pip" and "mutual" are tracked
// separately, as the plan requires. Host-buildable (saved as encounters.json).
//
// Stage 1 records Pip peers heard over BLE. Pwnagotchi peers (Stage 2) share the
// same store with kind = Pwnagotchi. The mutual field stays Unknown until a
// second device and the GATT exchange exist (Stage 1 part 2, F5b).
namespace pip::social {

enum class PeerKind : uint8_t { Pip = 0, Pwnagotchi = 1 };
enum class Mutual : uint8_t { Unknown = 0, No = 1, Yes = 2 };

struct Encounter {
    PeerKind kind = PeerKind::Pip;
    uint64_t peer_id = 0;
    std::string name;
    int64_t first_seen = 0;  // epoch seconds, or 0 before a clock is set
    int64_t last_seen = 0;
    uint32_t count = 0;
    int8_t best_rssi = -128;  // strongest (closest to 0) dBm heard
    Mutual mutual = Mutual::Unknown;
};

class Encounters {
public:
    static constexpr size_t kMax = 64;

    // Record a sighting, merging by (kind, peer_id). A non-empty name replaces
    // the stored one; an empty name keeps it. Returns true when a new peer (a
    // new friend) is stored, false on a repeat. When the journal is full a
    // genuinely new peer evicts the least-recently-seen record; if they're all
    // newer (no clock yet), it isn't stored, and doesn't count as met.
    bool note(PeerKind kind, uint64_t peer_id, const std::string &name, int8_t rssi, int64_t now);

    // Set the mutual state for a known peer. No effect if the peer is unknown.
    void set_mutual(PeerKind kind, uint64_t peer_id, Mutual mutual);

    size_t size() const { return items_.size(); }
    bool empty() const { return items_.empty(); }
    // Newest first (by last_seen).
    const Encounter &at(size_t index) const { return items_[index]; }
    const Encounter *find(PeerKind kind, uint64_t peer_id) const;
    size_t mutual_count() const;  // how many have mutual == Yes
    void clear() { items_.clear(); }

    std::string to_json() const;
    bool from_json(const char *text);  // tolerant; false only on unusable input

private:
    void sort_newest_first();
    std::vector<Encounter> items_;  // kept sorted newest-first
};

// How many Pips new to this one may say hello in an hour. Anyone nearby can
// forge hellos while Pip is Visible, and each new one takes a place in this
// journal and an event in Pip's (review finding 14, 2026-12-22).
class HelloLimit {
public:
    static constexpr int kPerHour = 6;
    // Whether another new Pip is let in at `now_s`, seconds on a clock that
    // only runs forward (uptime). A yes counts.
    bool allow(int64_t now_s);

private:
    int64_t at_[kPerHour] = {};  // the last ones let in, a ring
    int next_ = 0;
    int count_ = 0;
};

}  // namespace pip::social
