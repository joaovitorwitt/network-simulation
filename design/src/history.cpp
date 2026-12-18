#include <netsim/design/document.hpp>
#include <netsim/design/history.hpp>

#include <utility>

namespace netsim::design {

void record(History& history, Document before) {
    history.past.push_back(std::move(before));
    if (history.past.size() > MaxUndoSteps) {
        // 200 small documents: moving them down by one is cheap, and a vector
        // keeps the code simpler than a ring buffer.
        history.past.erase(history.past.begin());
    }
    history.future.clear();
}

bool record_if_changed(History& history, const Document& before, const Document& doc) {
    if (before == doc) {
        return false;
    }
    record(history, before);
    return true;
}

bool can_undo(const History& history) {
    return !history.past.empty();
}

bool can_redo(const History& history) {
    return !history.future.empty();
}

bool undo(History& history, Document& doc) {
    if (history.past.empty()) {
        return false;
    }
    history.future.push_back(std::move(doc));
    doc = std::move(history.past.back());
    history.past.pop_back();
    return true;
}

bool redo(History& history, Document& doc) {
    if (history.future.empty()) {
        return false;
    }
    history.past.push_back(std::move(doc));
    doc = std::move(history.future.back());
    history.future.pop_back();
    return true;
}

void clear(History& history) {
    history.past.clear();
    history.future.clear();
}

} // namespace netsim::design
