#include <cppfig/cppfig.h>

struct Port {
    static constexpr std::string_view path = "server.port";
    using value_type = int;
    static constexpr auto default_value() -> int { return 8080; }
};

// A setting where a Registry is expected.
void LoadSettingInsteadOfRegistry()
{
    auto loaded = cppfig::Configuration<Port>::FromDefaults();
    (void)loaded;
}
