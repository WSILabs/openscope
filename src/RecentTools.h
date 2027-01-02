// The tools used most recently, newest first, each once: what the slide's
// right-click menu offers to go back to (the last three). Select / Pan isn't
// recorded (it's always first in that menu), and the current tool isn't
// offered.
//
// For example, after tool B, Select, A, Select, A (current), it offers B.
#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

template <class Tool>
class RecentTools {
public:
    explicit RecentTools(Tool select, size_t keep = 8) : m_select(select), m_keep(keep) {}

    void used(Tool t) {
        if (t == m_select) return;
        m_list.erase(std::remove(m_list.begin(), m_list.end(), t), m_list.end());
        m_list.insert(m_list.begin(), t);
        if (m_list.size() > m_keep) m_list.resize(m_keep);
    }

    // The newest tool that isn't `current`, or `none` if there isn't one.
    Tool offer(Tool current, Tool none = Tool{}) const {
        for (const Tool& t : m_list)
            if (t != current) return t;
        return none;
    }

    // The newest `n` tools that aren't `current`, newest first.
    std::vector<Tool> offers(Tool current, size_t n) const {
        std::vector<Tool> out;
        for (const Tool& t : m_list)
            if (t != current && out.size() < n) out.push_back(t);
        return out;
    }

private:
    Tool m_select;
    size_t m_keep;
    std::vector<Tool> m_list;
};
