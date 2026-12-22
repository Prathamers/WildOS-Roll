import QtQuick
import org.kde.plasma.networkmanagement as PlasmaNM
import WildOS.Settings
import WildOS.UI as UI

// Why nothing loads, from the PC outwards: its own switches, the adapter,
// the network it joined, the router, then the internet and the proxy.
Topic {
    id: topic

    clearText: online ? qsTr("This PC is online. If one website or app won't load, the problem is probably at its end.")
        : qsTr("The connection looks right, but the internet wasn't tested, because updates go through Tor or a proxy.")

    property bool online: false
    property var net: ({})

    // NMDeviceState
    readonly property int disconnected: 30
    readonly property int needsPassword: 60
    readonly property int activated: 100

    function prepare() {
        confirmed = "";
        online = false;
        NetworkSettings.refresh();
        Firewall.refresh();
    }

    UI.NetworkAddress {
        id: address
    }

    UI.WiredPorts {
        id: ports
    }

    PlasmaNM.Handler {
        id: handler
    }

    // Asks again once a second until `ready` or for so many seconds.
    Timer {
        id: waiter
        property var ready: null
        property var then: null
        property int left: 0
        interval: 1000
        repeat: true
        onTriggered: {
            if (ready() || --left <= 0) {
                stop();
                then();
            }
        }
    }

    function wait(seconds, ready, then) {
        waiter.ready = ready;
        waiter.then = then;
        waiter.left = seconds;
        waiter.restart();
    }

    function inUse() {
        return net.devices.filter(d => d.state === activated);
    }

    function joining() {
        return PcCheck.network().devices.some(d => d.state > disconnected && d.state < activated && d.state !== needsPassword);
    }

    function rejoin(done) {
        PcCheck.reconnect(NetworkSettings.current.uuid, done);
    }

    function reconnectVpn(uuid) {
        return done => PcCheck.reconnect(uuid, done);
    }

    steps: [
        { label: qsTr("Flight mode and switches"), run: switches },
        { label: qsTr("Network adapter"), run: adapter },
        { label: qsTr("Your network"), run: joined },
        { label: qsTr("The internet"), run: internet },
        { label: qsTr("Proxy"), run: proxy },
        { label: qsTr("Network type"), run: kind }
    ]

    function switches(report) {
        net = PcCheck.network();
        if (!net.running) {
            report({ findings: [{ id: "service", blocks: true, icon: "wifi-off", title: qsTr("The network service isn't running"),
                text: qsTr("Restart the PC to start it again.") }] });
            return;
        }
        // A cable works in flight mode, as on Windows.
        if (PlasmaNM.Configuration.airplaneModeEnabled && inUse().length === 0) {
            report({ findings: [{ id: "flight", blocks: true, icon: "airplane", title: qsTr("Flight mode is on"),
                text: qsTr("Flight mode is on, so wireless connections are off."),
                fix: done => {
                    handler.enableAirplaneMode(false);
                    PlasmaNM.Configuration.airplaneModeEnabled = false;
                    PcCheck.setWifi(true, done);
                } }] });
            return;
        }
        if (!net.networking) {
            report({ findings: [{ id: "networking", blocks: true, icon: "wifi-off", title: qsTr("Networking is switched off"),
                text: qsTr("Fix switches it back on."), fix: done => PcCheck.setNetworking(true, done) }] });
            return;
        }
        if (net.wifi && inUse().length === 0) {
            if (!net.wifiSwitch) {
                report({ findings: [{ id: "wifiswitch", blocks: true, icon: "wifi-off", title: qsTr("Wi-Fi is switched off on the computer itself"),
                    text: qsTr("Look for a Wi-Fi switch or key on it.") }] });
                return;
            }
            if (!net.wifiOn) {
                report({ findings: [{ id: "wifi", blocks: true, icon: "wifi-off", title: qsTr("Wi-Fi is off"),
                    text: qsTr("Fix switches it back on."), fix: done => PcCheck.setWifi(true, done) }] });
                return;
            }
        }
        report({});
    }

    function adapter(report) {
        if (net.devices.length > 0) {
            report({});
            return;
        }
        report({ findings: [{ id: "adapter", blocks: true, icon: "ethernet",
            title: net.driverless ? qsTr("The network adapter has no driver") : qsTr("No network adapter found"),
            text: net.driverless ? qsTr("Devices shows what it needs.")
                : qsTr("Shut the PC down, unplug it for a minute, then start it again."),
            link: { text: qsTr("Devices"), page: "hardware" } }] });
    }

    function joined(report) {
        if (!address.missing && inUse().length === 0 && joining()) {
            // As long as a router may take to give out an address.
            wait(50, () => address.missing || !joining(), () => {
                net = PcCheck.network();
                NetworkSettings.refresh();
                look(report);
            });
            return;
        }
        look(report);
    }

    function look(report) {
        const choose = { text: qsTr("Choose a network"), page: "network" };
        if (address.missing) {
            report({ findings: [{ id: "address", blocks: true, icon: address.problem.wifi ? "wifi" : "ethernet", title: address.title, text: address.text,
                fix: done => {
                    address.retry();
                    wait(45, () => !address.trying, () => done(!address.missing));
                } }] });
            return;
        }
        const used = inUse();
        if (used.length > 0) {
            report({ note: qsTr("Connected to %1").arg(used[0].name) });
            return;
        }
        const asking = net.devices.find(d => d.state === needsPassword);
        if (asking) {
            report({ findings: [{ id: "password", blocks: true, icon: "wifi", title: qsTr("“%1” is waiting for its password").arg(asking.name),
                text: qsTr("Choose the network again and type the password."), link: choose }] });
            return;
        }
        const cable = net.devices.find(d => !d.wifi && d.state === disconnected);
        const wifi = net.devices.find(d => d.wifi && d.state === disconnected);
        if (cable || (wifi && NetworkSettings.savedWifi.length > 0)) {
            report({ findings: [{ id: "joined", blocks: true, icon: cable ? "ethernet" : "wifi", title: qsTr("Not connected to a network"),
                text: qsTr("Fix connects again, or choose a network yourself."), link: choose,
                fix: done => {
                    if (cable) {
                        ports.connectPort(cable.interface);
                        wait(45, () => ports.busy.length === 0 && !joining(), () => done(true));
                    } else {
                        PcCheck.connectDevice(wifi.interface, done);
                    }
                } }] });
            return;
        }
        if (wifi) {
            report({ findings: [{ id: "joined", blocks: true, icon: "wifi", title: qsTr("Not connected to a network"),
                text: "", link: choose }] });
            return;
        }
        report({ findings: [{ id: "cable", blocks: true, icon: "ethernet", title: qsTr("No network cable is plugged in"),
            text: qsTr("Plug it in at both ends, or try another cable.") }] });
    }

    function internet(report) {
        const current = NetworkSettings.current;
        const servers = current.dnsServers || [];
        PcCheck.internet(servers, answer => {
            online = answer.result === "online";
            if (online || answer.result === "unknown") {
                report({ note: online ? qsTr("You are online.") : qsTr("Not tested") });
                return;
            }
            if (answer.result === "portal") {
                report({ findings: [{ id: "portal", blocks: true, icon: "account", title: qsTr("This network needs you to sign in."),
                    text: qsTr("Sign in on the page it shows, then check again."),
                    link: { text: qsTr("Open sign-in page"), url: answer.address } }] });
                return;
            }
            if (answer.result === "clock") {
                report({ findings: [{ id: "clock", blocks: true, icon: "clock", title: qsTr("The date or time is wrong"),
                    text: qsTr("Secure websites won't load until it's right."), link: { text: qsTr("Date and time"), page: "datetime" } }] });
                return;
            }
            // With a VPN on, everything past the PC goes through it.
            const dropped = NetworkSettings.killSwitchState === "blocking" ? NetworkSettings.vpns.find(v => v.state === "dropped") : null;
            if (dropped) {
                report({ findings: [{ id: "vpn", blocks: true, icon: "vpn", title: qsTr("The VPN has dropped"),
                    text: qsTr("The kill switch holds the internet back until “%1” is connected. Fix connects it again.").arg(dropped.name),
                    link: { text: qsTr("Advanced network settings"), page: "networkadvanced" }, fix: reconnectVpn(dropped.uuid) }] });
                return;
            }
            if (net.vpn.uuid) {
                report({ findings: [{ id: "vpn", blocks: true, icon: "vpn", title: qsTr("Nothing comes back through the VPN"),
                    text: qsTr("Fix connects “%1” again.").arg(net.vpn.name),
                    link: { text: qsTr("Advanced network settings"), page: "networkadvanced" }, fix: reconnectVpn(net.vpn.uuid) }] });
                return;
            }
            // Work networks often let nothing out but their proxy, which
            // the next step looks at.
            if (NetworkSettings.proxy.mode !== "off") {
                report({ note: qsTr("Not tested") });
                return;
            }
            if (current.address && !current.gateway) {
                report({ findings: [{ id: "gateway", blocks: true, icon: "ethernet", title: qsTr("This network has no way out to the internet"),
                    text: current.manual ? qsTr("Its IP address was typed in by hand, without a gateway.")
                        : qsTr("Restart the router. Fix joins the network again."),
                    link: { text: qsTr("Advanced network settings"), page: "networkadvanced" }, fix: current.manual ? undefined : rejoin }] });
                return;
            }
            PcCheck.router(current.gateway || "", router => outside(report, answer.result, router, current, servers));
        });
    }

    function outside(report, result, router, current, servers) {
        if (router === "no") {
            report({ findings: [{ id: "router", blocks: true, icon: current.wifi ? "wifi" : "ethernet", title: qsTr("Your router isn't answering"),
                text: qsTr("Restart the router. Fix joins the network again."), fix: rejoin }] });
            return;
        }
        if (result === "blocked") {
            report({ findings: [{ id: "blocked", blocks: true, icon: "firewall", title: qsTr("Something on the way blocks the connection"),
                text: qsTr("A firewall on this network or your internet provider may be stopping it.") }] });
            return;
        }
        if (current.dnsOnly) {
            report({ findings: [{ id: "dnschosen", blocks: true, icon: "globe", title: qsTr("The DNS servers you chose don't answer"),
                text: qsTr("This network uses only those to find websites. You can choose others."),
                link: { text: qsTr("Advanced network settings"), page: "networkadvanced" } }] });
            return;
        }
        // A router that looks names up itself answers with nothing when its
        // own line is down.
        if (result === "names" && servers.some(s => s !== current.gateway)) {
            report({ findings: [{ id: "dns", blocks: true, icon: "globe", title: qsTr("Websites can't be found by name"),
                text: qsTr("The DNS servers that look up their names find nothing. Fix joins the network again."),
                link: { text: qsTr("Advanced network settings"), page: "networkadvanced" }, fix: rejoin }] });
            return;
        }
        report({ findings: [{ id: "line", blocks: true, icon: "globe", title: qsTr("Nothing past your router answers"),
            text: qsTr("Restart the router. If your other devices are offline too, ask your internet provider.") }] });
    }

    function proxy(report) {
        const set = NetworkSettings.proxy;
        if (set.mode !== "manual" || !set.host) {
            report({ note: set.mode === "off" || set.mode === "manual" ? qsTr("Off") : qsTr("Not tested") });
            return;
        }
        const name = set.host + ":" + set.port;
        PcCheck.answers(set.host, set.port, ok => report(ok ? { note: name } : { findings: [{ id: "proxy", icon: "globe",
            title: qsTr("The proxy doesn't answer"),
            text: qsTr("Browsers and apps go through %1. Correct it or turn it off.").arg(name),
            link: { text: qsTr("Advanced network settings"), page: "networkadvanced" } }] }));
    }

    function kind(report) {
        const closed = Firewall.linkNetworks.find(n => !n.open && n.kind !== "work");
        report(closed ? { findings: [{ id: "public", info: true, icon: "firewall", title: qsTr("Other devices can't reach this PC"),
            text: qsTr("“%1” is treated as public. That doesn't stop the internet.").arg(closed.name),
            link: { text: qsTr("Firewall"), page: "firewall" } }] } : {});
    }
}
