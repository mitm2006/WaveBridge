#include "Discovery/ProcessTree.h"
#include "Core/ComPtr.h"
#include "Core/StringUtil.h"

#include <windows.h>
#include <tlhelp32.h>
#include <cwctype>

namespace wavebridge {

void ProcessTree::captureLiveSnapshot() {
    nodes_.clear();

    UniqueHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot) {
        return;
    }

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snapshot.get(), &entry)) {
        return;
    }

    do {
        ProcessNode node;
        node.pid = entry.th32ProcessID;
        node.parentPid = entry.th32ParentProcessID;
        node.exeName = entry.szExeFile;
        nodes_.emplace(node.pid, std::move(node));
    } while (Process32NextW(snapshot.get(), &entry));
}

void ProcessTree::setEntries(const std::vector<ProcessNode>& nodes) {
    nodes_.clear();
    for (const auto& n : nodes) {
        nodes_[n.pid] = n;
    }
}

bool ProcessTree::contains(uint32_t pid) const {
    return nodes_.find(pid) != nodes_.end();
}

uint32_t ProcessTree::getParentPid(uint32_t pid) const {
    auto it = nodes_.find(pid);
    return it != nodes_.end() ? it->second.parentPid : 0;
}

const ProcessNode* ProcessTree::find(uint32_t pid) const {
    auto it = nodes_.find(pid);
    return it != nodes_.end() ? &it->second : nullptr;
}

bool ProcessTree::hasAncestorInSet(uint32_t pid, const std::unordered_set<uint32_t>& selectedPids) const {
    if (pid == 0 || selectedPids.empty()) {
        return false;
    }
    std::unordered_set<uint32_t> visited;
    uint32_t current = pid;

    // Guard against PID reuse cycles in process snapshots.
    for (int depth = 0; depth < 64; ++depth) {
        auto it = nodes_.find(current);
        if (it == nodes_.end()) {
            break;
        }
        uint32_t parent = it->second.parentPid;
        if (parent == 0 || parent == current || !visited.insert(parent).second) {
            break;
        }
        if (selectedPids.find(parent) != selectedPids.end()) {
            return true;
        }
        current = parent;
    }
    return false;
}

bool ProcessTree::hasDescendantInSet(uint32_t pid, const std::unordered_set<uint32_t>& selectedPids) const {
    if (pid == 0 || selectedPids.empty()) {
        return false;
    }
    for (uint32_t candidate : selectedPids) {
        if (candidate == pid) {
            continue;
        }
        std::unordered_set<uint32_t> single{pid};
        if (hasAncestorInSet(candidate, single)) {
            return true;
        }
    }
    return false;
}

bool ProcessTree::wouldOverlapSelection(uint32_t pid, const std::unordered_set<uint32_t>& selectedPids) const {
    if (selectedPids.find(pid) != selectedPids.end()) {
        return false; // Already selected itself; not a parent/child conflict.
    }
    return hasAncestorInSet(pid, selectedPids) || hasDescendantInSet(pid, selectedPids);
}

std::wstring ProcessTree::queryExecutablePath(uint32_t pid) {
    if (pid == 0) {
        return {};
    }
    UniqueHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process) {
        return {};
    }
    wchar_t buffer[MAX_PATH * 2]{};
    DWORD size = static_cast<DWORD>(std::size(buffer));
    if (QueryFullProcessImageNameW(process.get(), 0, buffer, &size) && size > 0) {
        return std::wstring(buffer, size);
    }
    return {};
}

std::wstring ProcessTree::deriveDisplayName(const std::wstring& exePath, const std::wstring& exeName) {
    std::wstring name = exeName.empty() ? fileNameFromPath(exePath) : exeName;
    if (name.empty()) {
        return L"Unknown Process";
    }
    if (name.size() > 4 && equalsIgnoreCase(name.substr(name.size() - 4), L".exe")) {
        name.resize(name.size() - 4);
    }
    if (!name.empty()) {
        name[0] = static_cast<wchar_t>(std::towupper(name[0]));
    }
    return name;
}

} // namespace wavebridge
