#pragma once

#include <QHostAddress>
#include <QList>
#include <QString>
#include <QStringList>

namespace WebRemote {

// This device's addresses another one on a local network may open, the
// likeliest first. There can be several (Wi-Fi, a hotspot of its own, a cable,
// a VPN, a car's insides), most of them out of the other's reach, and which
// one it's on isn't known: a view shows one and lets the user move to the next.
// On Android LocalAddresses.java says instead (RemoteControl::setAddressProvider()).
struct Interface {
    enum class Kind { Wifi, Ethernet, Other, Virtual };
    QString name;
    Kind kind = Kind::Other;
    bool up = true;
    bool loopback = false;
    QList<QPair<QHostAddress, int>> addresses; // with the prefix length
};

QList<Interface> interfaces();

// Private IPv4 addresses, Wi-Fi's and Ethernet's first, what is virtual (VPNs,
// containers, bridges) last; otherwise in the system's order.
QStringList rank(const QList<Interface>& interfaces);

// `hosts` with `worked` first: the address a client last came in by, if it is
// still among them.
QStringList withWorkedFirst(QStringList hosts, const QString& worked);

// An address of a local network: loopback, private, link-local, or of one of
// the subnets this device is on itself. An IPv4 one in IPv6's clothes counts.
bool isLocalPeer(const QHostAddress& peer, const QList<Interface>& interfaces);

} // namespace WebRemote
