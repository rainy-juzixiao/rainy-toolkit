#ifndef RAINY_FOUNDATION_IO_NET_ALPN_PROTOCOLS_HPP
#define RAINY_FOUNDATION_IO_NET_ALPN_PROTOCOLS_HPP

#include <rainy/core/collections/vector.hpp>
#include <rainy/core/text/string.hpp>
#include <rainy/core/type_traits/limits.hpp>
#include <system_error>

namespace rainy::foundation::io::net::implements {
    class alpn_protocols {
    public:
        using protocol_list = core::collections::vector<core::text::string>;
        using wire_list = core::collections::vector<unsigned char>;

        template <typename Apply>
        std::error_code configure(const protocol_list &protocols, Apply apply) noexcept {
            try {
                wire_list wire;
                for (const auto &protocol: protocols) {
                    if (protocol.empty() || protocol.size() > 255 ||
                        wire.size() > (utility::numeric_limits<unsigned int>::max)() - protocol.size() - 1) {
                        return std::make_error_code(std::errc::invalid_argument);
                    }
                    wire.push_back(static_cast<unsigned char>(protocol.size()));
                    wire.insert(wire.end(), protocol.begin(), protocol.end());
                }

                auto stored_protocols = protocols;
                if (const auto error = apply(wire)) {
                    return error;
                }
                protocols_.swap(stored_protocols);
                wire_.swap(wire);
                return {};
            } catch (...) {
                return std::make_error_code(std::errc::not_enough_memory);
            }
        }

        const protocol_list &protocols() const noexcept {
            return protocols_;
        }

        const wire_list &wire() const noexcept {
            return wire_;
        }

    private:
        protocol_list protocols_;
        wire_list wire_;
    };
}
#endif
