#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace wavebridge {

struct ProcessNode {
    uint32_t pid = 0;
    uint32_t parentPid = 0;
    std::wstring exeName;
    std::wstring exePath;
    std::wstring displayName;
};

/**
 * @brief Tracks parent-child relationships between OS processes and resolves executable paths.
 */
class ProcessTree {
public:
    /**
     * @brief Captures a live snapshot of all Windows processes via CreateToolhelp32Snapshot.
     */
    void captureLiveSnapshot();

    /**
     * @brief Populates the tree manually (used by unit tests).
     */
    void setEntries(const std::vector<ProcessNode>& nodes);

    bool contains(uint32_t pid) const;
    uint32_t getParentPid(uint32_t pid) const;
    const ProcessNode* find(uint32_t pid) const;

    /**
     * @brief Returns true if any strict ancestor of `pid` is in `selectedPids`.
     */
    bool hasAncestorInSet(uint32_t pid, const std::unordered_set<uint32_t>& selectedPids) const;

    /**
     * @brief Returns true if any strict descendant of `pid` is in `selectedPids`.
     */
    bool hasDescendantInSet(uint32_t pid, const std::unordered_set<uint32_t>& selectedPids) const;

    /**
     * @brief Returns true if selecting `pid` would overlap (ancestor or descendant) with `selectedPids`.
     */
    bool wouldOverlapSelection(uint32_t pid, const std::unordered_set<uint32_t>& selectedPids) const;

    /**
     * @brief Resolves full executable path for a PID using Win32 APIs.
     */
    static std::wstring queryExecutablePath(uint32_t pid);

    /**
     * @brief Derives a human-friendly display name from an executable path or name.
     */
    static std::wstring deriveDisplayName(const std::wstring& exePath, const std::wstring& exeName);

private:
    std::unordered_map<uint32_t, ProcessNode> nodes_;
};

} // namespace wavebridge
