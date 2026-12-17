#pragma once

#include "rust/cxx.h"
#include <cstddef>
#include <cstdint>
#include <functional>

namespace xr_rust {

class IniIncludeLoader {
public:
    IniIncludeLoader() = default;
    explicit IniIncludeLoader(::std::function<bool(const char*)> allow)
        : allow_(::std::move(allow)) {}

    bool allowed(::rust::Slice<const ::std::uint8_t> path) const;

private:
    ::std::function<bool(const char*)> allow_;
};

class LocatorInitHost {
public:
    bool insert_path(
        ::rust::Slice<const ::std::uint8_t> alias,
        ::std::size_t state,
        ::std::uint32_t flags) const;
    void set_ready() const;
    void log(::rust::Slice<const ::std::uint8_t> message) const;
    void finish_logs(
        ::rust::Slice<const ::std::uint8_t> logs_dir,
        ::rust::Slice<const ::std::uint8_t> latest,
        ::rust::Slice<const ::std::uint8_t> debug,
        bool no_log) const;
    bool set_path_root(
        ::rust::Slice<const ::std::uint8_t> alias,
        ::rust::Slice<const ::std::uint8_t> root) const;
    void rescan_path(::rust::Slice<const ::std::uint8_t> alias) const;
};

class LocatorAuthHost {
public:
    ::rust::Vec<::std::uint8_t> settings() const;
    void debug_save_settings() const;
};

} // namespace xr_rust




