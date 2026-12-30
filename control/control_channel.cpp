#include "control_channel.h"

#include <algorithm>
#include <utility>

#include <asio/buffer.hpp>
#include <asio/ip/host_name.hpp>

namespace control {

namespace {

[[nodiscard]] asio::ip::udp::endpoint controlEndpoint() {
    return {asio::ip::make_address(kControlGroup), kControlPort};
}

[[nodiscard]] bool sameInterface(const net::Interface& a, const net::Interface& b) {
    return a.name == b.name && a.address == b.address;
}

}  // namespace

struct ControlChannel::Link {
    Link(asio::io_context& io, net::Interface via)
    : iface{std::move(via)}
    , socket{io} {
        net::configureBidirectional(socket, controlEndpoint(), iface, {.hops = 1, .loopback = true});
        socket.non_blocking(true);
    }

    net::Interface iface;
    asio::ip::udp::socket socket;
    std::array<std::uint8_t, kMaxControlBytes> buffer{};
};

struct ControlChannel::State {
    State(asio::io_context& context, std::string name, Handler callback)
    : io{context}
    , timer{context}
    , interfaceName{std::move(name)}
    , handler{std::move(callback)} {
    }

    asio::io_context& io;
    asio::steady_timer timer;
    std::string interfaceName;
    Handler handler;
    std::vector<std::shared_ptr<Link>> links;
    bool stopping = false;
};

ControlChannel::ControlChannel(asio::io_context& io, std::string interfaceName, Handler handler)
: state_{std::make_shared<State>(io, std::move(interfaceName), std::move(handler))} {
}

ControlChannel::~ControlChannel() {
    stop();
}

void ControlChannel::start() {
    refresh(state_);
}

void ControlChannel::stop() {
    state_->stopping = true;
    state_->timer.cancel();
    for (const auto& link : state_->links) {
        asio::error_code ignored;
        link->socket.close(ignored);
    }
    state_->links.clear();
}

void ControlChannel::send(const Message& message) {
    const std::vector<std::uint8_t> bytes = encode(message);
    for (const auto& link : state_->links) {
        asio::error_code ignored;
        link->socket.send_to(asio::buffer(bytes), controlEndpoint(), 0, ignored);
    }
}

// Drops the links whose interface is gone, and opens those of new ones.
void ControlChannel::refresh(const std::shared_ptr<State>& state) {
    const std::vector<net::Interface> present = net::enumerate();

    std::erase_if(state->links, [&present](const std::shared_ptr<Link>& link) {
        const bool gone = std::none_of(present.begin(), present.end(),
            [&link](const net::Interface& iface) { return sameInterface(iface, link->iface); });
        if (gone) {
            asio::error_code ignored;
            link->socket.close(ignored);
        }
        return gone;
    });

    for (const net::Interface& iface : present) {
        const bool wanted = state->interfaceName.empty() || iface.name == state->interfaceName
            || iface.description == state->interfaceName || iface.address.to_string() == state->interfaceName;
        const bool known = std::any_of(state->links.begin(), state->links.end(),
            [&iface](const std::shared_ptr<Link>& link) { return sameInterface(iface, link->iface); });
        if (!wanted || known) {
            continue;
        }
        try {
            state->links.push_back(std::make_shared<Link>(state->io, iface));
        } catch (const asio::system_error&) {
            continue;       // some interfaces cannot do multicast after all; the next round tries again
        }
        receive(state, state->links.back());
    }

    state->timer.expires_after(kRefreshInterval);
    state->timer.async_wait([state](const asio::error_code& ec) {
        if (!ec && !state->stopping) {
            refresh(state);
        }
    });
}

void ControlChannel::receive(const std::shared_ptr<State>& state, const std::shared_ptr<Link>& link) {
    link->socket.async_receive(asio::buffer(link->buffer),
        [state, link](const asio::error_code& ec, std::size_t n) {
            if (state->stopping || !link->socket.is_open()) {
                return;
            }
            if (!ec) {
                if (const auto message = decode(std::span{link->buffer}.first(n))) {
                    state->handler(*message, link->iface);
                }
            }
            if (!state->stopping && link->socket.is_open()) {
                receive(state, link);
            }
        });
}

struct Beacon::State {
    State(asio::io_context& io, ControlChannel& out, Source what)
    : timer{io}
    , channel{out}
    , source{std::move(what)} {
    }

    asio::steady_timer timer;
    ControlChannel& channel;
    Source source;
    bool stopping = false;
};

Beacon::Beacon(asio::io_context& io, ControlChannel& channel, Source source)
: state_{std::make_shared<State>(io, channel, std::move(source))} {
}

Beacon::~Beacon() {
    stop();
}

void Beacon::start() {
    announce();
    schedule(state_);
}

void Beacon::stop() {
    state_->stopping = true;
    state_->timer.cancel();
}

void Beacon::announce() {
    state_->channel.send(state_->source());
}

void Beacon::schedule(const std::shared_ptr<State>& state) {
    state->timer.expires_after(kInterval);
    state->timer.async_wait([state](const asio::error_code& ec) {
        if (!ec && !state->stopping) {
            state->channel.send(state->source());
            schedule(state);
        }
    });
}

std::string defaultName() {
    asio::error_code ec;
    std::string name = asio::ip::host_name(ec);
    name = name.substr(0, std::min(name.find('.'), kMaxNameBytes));
    return validName(name) ? name : "vergil";
}

}  // namespace control
