#include "core.h"

#ifdef _WIN32
#include <iphlpapi.h>
#include <netioapi.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")
#else
#include <sys/ioctl.h>
#include <net/if.h>
#include <ifaddrs.h>
#include <stdio.h>
#endif
#if defined(__APPLE__)
#include <net/if_dl.h>
#include <net/if_media.h>
#include <net/if_types.h>
#endif

int nsu_same_adapter(const NsuAdapter *a, const NsuAdapter *b) {
    return a->index == b->index && !strcmp(a->ip, b->ip) && !strcmp(a->mac, b->mac);
}

#ifdef _WIN32

int nsu_network_links(NsuLinks *links) {
    ULONG size = 16384, result = 0;
    IP_ADAPTER_ADDRESSES *list = NULL, *a;
    SOCKADDR_INET destination;
    MIB_IPFORWARD_ROW2 route;
    ULONG wired_metric = 0xFFFFFFFFu, wifi_metric = 0xFFFFFFFFu;
    int attempt;
    memset(links, 0, sizeof(*links));
    memset(&destination, 0, sizeof(destination));
    destination.Ipv4.sin_family = AF_INET;
    InetPtonA(AF_INET, "2.2.2.2", &destination.Ipv4.sin_addr);
    for (attempt = 0; attempt < 3; attempt++) {
        free(list);
        list = (IP_ADAPTER_ADDRESSES *)malloc(size);
        if (!list)
            return 0;
        result = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                           GAA_FLAG_SKIP_DNS_SERVER,
                                       NULL, list, &size);
        if (result != ERROR_BUFFER_OVERFLOW)
            break;
    }
    if (result != NO_ERROR) {
        free(list);
        return result == ERROR_NO_DATA;
    }
    for (a = list; a; a = a->Next) {
        MIB_IF_ROW2 row;
        NsuAdapter *target;
        ULONG *metric;
        SOCKADDR_INET source;
        if (a->OperStatus != IfOperStatusUp || a->PhysicalAddressLength != 6 ||
            (a->IfType != IF_TYPE_ETHERNET_CSMACD && a->IfType != IF_TYPE_IEEE80211))
            continue;
        memset(&row, 0, sizeof(row));
        row.InterfaceLuid = a->Luid;
        if (GetIfEntry2(&row) != NO_ERROR || !row.InterfaceAndOperStatusFlags.HardwareInterface ||
            row.InterfaceAndOperStatusFlags.FilterInterface)
            continue;
        if (a->IfType == IF_TYPE_IEEE80211)
            links->wifi_connected = 1;
        else
            links->wired_connected = 1;
        memset(&route, 0, sizeof(route));
        memset(&source, 0, sizeof(source));
        if (GetBestRoute2(&a->Luid, 0, NULL, &destination, 0, &route, &source) != NO_ERROR ||
            !source.Ipv4.sin_addr.S_un.S_addr ||
            (ntohl(source.Ipv4.sin_addr.S_un.S_addr) >> 16) == 0xa9fe)
            continue;
        target = a->IfType == IF_TYPE_IEEE80211 ? &links->wifi : &links->wired;
        metric = a->IfType == IF_TYPE_IEEE80211 ? &wifi_metric : &wired_metric;
        if (target->index && a->Ipv4Metric >= *metric)
            continue;
        *metric = a->Ipv4Metric;
        target->index = (int)a->IfIndex;
        InetNtopA(AF_INET, &source.Ipv4.sin_addr, target->ip, sizeof(target->ip));
        snprintf(target->mac, sizeof(target->mac), "%02x%02x%02x%02x%02x%02x", a->PhysicalAddress[0],
                 a->PhysicalAddress[1], a->PhysicalAddress[2], a->PhysicalAddress[3],
                 a->PhysicalAddress[4], a->PhysicalAddress[5]);
        if (a->FriendlyName)
            WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, target->name, sizeof(target->name), NULL,
                                NULL);
        else
            nsu_strlcpy(target->name, a->AdapterName ? a->AdapterName : "", sizeof(target->name));
    }
    free(list);
    return 1;
}

#else /* POSIX */

typedef struct {
    char name[IFNAMSIZ];
    int index;
    int kind; /* NSU_WIRED or NSU_WIFI or 0 */
    int connected;
    char mac[16];
    char ip[48];
} IfCandidate;

static int is_virtual_prefix(const char *name) {
    static const char *prefixes[] = {"lo",      "docker", "veth",   "br-",     "virbr",   "tun",    "tap",
                                     "utun",    "awdl",   "llw",    "bridge",  "ap1",     "anpi",   "gif",
                                     "stf",     "ham",    "p2p",    "vboxnet", "vmnet",   "tailscale",
                                     "wg",      "zt",     "cni",    "flannel", "kube",    "podman", "dummy",
                                     "zt",      "tunl",   "ipsec"};
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++)
        if (!strncmp(name, prefixes[i], strlen(prefixes[i])))
            return 1;
    return 0;
}

static void fill_mac(char out[16], const unsigned char *bytes) {
    snprintf(out, 16, "%02x%02x%02x%02x%02x%02x", bytes[0], bytes[1], bytes[2], bytes[3], bytes[4],
             bytes[5]);
}

int nsu_network_links(NsuLinks *links) {
    struct ifaddrs *ifs = NULL, *ifa;
    IfCandidate cands[64];
    int ncand = 0;
    memset(links, 0, sizeof(*links));
    memset(cands, 0, sizeof(cands));
    if (getifaddrs(&ifs) != 0)
        return 0;
    for (ifa = ifs; ifa; ifa = ifa->ifa_next) {
        IfCandidate *c = NULL;
        if (!ifa->ifa_name || !ifa->ifa_addr)
            continue;
        if (is_virtual_prefix(ifa->ifa_name))
            continue;
        for (int i = 0; i < ncand; i++)
            if (!strcmp(cands[i].name, ifa->ifa_name)) {
                c = &cands[i];
                break;
            }
        if (!c) {
            if (ncand >= 64)
                continue;
            c = &cands[ncand++];
            memset(c, 0, sizeof(*c));
            nsu_strlcpy(c->name, ifa->ifa_name, sizeof(c->name));
            c->index = (int)if_nametoindex(ifa->ifa_name);
        }
        if ((ifa->ifa_flags & IFF_UP) && (ifa->ifa_flags & IFF_RUNNING))
            c->connected = 1;
#if defined(__APPLE__)
        if (ifa->ifa_addr->sa_family == AF_LINK) {
            struct sockaddr_dl *sdl = (struct sockaddr_dl *)ifa->ifa_addr;
            c->kind = sdl->sdl_type == IFT_ETHER ? NSU_WIRED : 0;
            if (sdl->sdl_alen == 6)
                fill_mac(c->mac, (const unsigned char *)LLADDR(sdl));
        }
        if (ifa->ifa_addr->sa_family == AF_INET) {
            struct sockaddr_in *sin = (struct sockaddr_in *)ifa->ifa_addr;
            const unsigned char *b = (const unsigned char *)&sin->sin_addr.s_addr;
            if (b[0] != 127 && !(b[0] == 169 && b[1] == 254) && sin->sin_addr.s_addr != 0 && !c->ip[0])
                inet_ntop(AF_INET, &sin->sin_addr, c->ip, sizeof(c->ip));
        }
#else
        if (ifa->ifa_addr->sa_family == AF_PACKET) {
            /* Physical address is read with ioctl below; AF_PACKET only contributes link flags. */
        }
        if (ifa->ifa_addr->sa_family == AF_INET) {
            struct sockaddr_in *sin = (struct sockaddr_in *)ifa->ifa_addr;
            const unsigned char *b = (const unsigned char *)&sin->sin_addr.s_addr;
            if (b[0] != 127 && !(b[0] == 169 && b[1] == 254) && sin->sin_addr.s_addr != 0 && !c->ip[0])
                inet_ntop(AF_INET, &sin->sin_addr, c->ip, sizeof(c->ip));
        }
#endif
    }
    freeifaddrs(ifs);
#ifndef _WIN32
    int probe = socket(AF_INET, SOCK_DGRAM, 0);
#endif
#if defined(__APPLE__)
    /* macOS 26+ returns 02:00:00:00:00:00 for link addresses through getifaddrs().
       Fall back to the system's own ifconfig output, which reports the real address. */
    {
        int need_fallback = 0;
        for (int i = 0; i < ncand; i++) {
            if (!strncmp(cands[i].name, "en", 2) &&
                (!cands[i].mac[0] || !strcmp(cands[i].mac, "020000000000")))
                need_fallback = 1;
        }
        if (need_fallback) {
            FILE *fp = popen("/sbin/ifconfig -a 2>/dev/null", "r");
            if (fp) {
                char line[256];
                char current[IFNAMSIZ] = "";
                while (fgets(line, sizeof(line), fp)) {
                    if (line[0] && line[0] != ' ' && line[0] != '\t') {
                        char *colon = strchr(line, ':');
                        if (colon) {
                            *colon = '\0';
                            nsu_strlcpy(current, line, sizeof(current));
                        }
                    } else {
                        const char *p = strstr(line, "ether ");
                        unsigned int b[6];
                        if (p && sscanf(p + 6, "%x:%x:%x:%x:%x:%x", &b[0], &b[1], &b[2], &b[3],
                                        &b[4], &b[5]) == 6) {
                            unsigned char mb[6];
                            for (int k = 0; k < 6; k++) mb[k] = (unsigned char)b[k];
                            for (int i = 0; i < ncand; i++)
                                if (!strcmp(cands[i].name, current)) fill_mac(cands[i].mac, mb);
                        }
                    }
                }
                pclose(fp);
            }
            /* The OS may also mask ifconfig for unsigned/ad-hoc binaries; networksetup still
               reports the hardware address, which is the best available fallback. */
            FILE *ns = popen("/usr/sbin/networksetup -listallhardwareports 2>/dev/null", "r");
            if (ns) {
                char line[256];
                char device[IFNAMSIZ] = "";
                while (fgets(line, sizeof(line), ns)) {
                    if (!strncmp(line, "Device:", 7)) {
                        const char *p = line + 7;
                        while (*p == ' ' || *p == '\t') p++;
                        nsu_strlcpy(device, p, sizeof(device));
                        char *nl = strpbrk(device, "\r\n");
                        if (nl) *nl = '\0';
                    } else {
                        const char *p = strstr(line, "Ethernet Address:");
                        unsigned int b[6];
                        if (p && device[0] &&
                            sscanf(p + strlen("Ethernet Address:"), " %x:%x:%x:%x:%x:%x", &b[0],
                                   &b[1], &b[2], &b[3], &b[4], &b[5]) == 6) {
                            unsigned char mb[6];
                            for (int k = 0; k < 6; k++) mb[k] = (unsigned char)b[k];
                            if (b[0] || b[1] || b[2] || b[3] || b[4] || b[5]) {
                                for (int i = 0; i < ncand; i++) {
                                    if (!strcmp(cands[i].name, device) &&
                                        (!cands[i].mac[0] || !strcmp(cands[i].mac, "020000000000")))
                                        fill_mac(cands[i].mac, mb);
                                }
                            }
                        }
                    }
                }
                pclose(ns);
            }
            for (int i = 0; i < ncand; i++)
                if (!strcmp(cands[i].mac, "020000000000")) cands[i].mac[0] = '\0';
        }
    }
#endif
    for (int i = 0; i < ncand; i++) {
        IfCandidate *c = &cands[i];
        if (c->index <= 0)
            continue;
#if defined(__APPLE__)
        if (c->kind == 0 || strncmp(c->name, "en", 2))
            continue;
        if (probe >= 0) {
            struct ifmediareq ifmr;
            memset(&ifmr, 0, sizeof(ifmr));
            nsu_strlcpy(ifmr.ifm_name, c->name, sizeof(ifmr.ifm_name));
            if (ioctl(probe, SIOCGIFMEDIA, &ifmr) == 0) {
                c->connected =
                    ((ifmr.ifm_status & IFM_AVALID) && (ifmr.ifm_status & IFM_ACTIVE)) ? 1 : 0;
                if (ifmr.ifm_active & IFM_IEEE80211)
                    c->kind = NSU_WIFI;
            } else {
                c->connected = 0;
            }
        }
#else
        {
            char path[256];
            struct ifreq ifr;
            snprintf(path, sizeof(path), "/sys/class/net/%s/wireless", c->name);
            if (access(path, F_OK) == 0) {
                c->kind = NSU_WIFI;
            } else {
                snprintf(path, sizeof(path), "/sys/class/net/%s/phy80211", c->name);
                c->kind = access(path, F_OK) == 0 ? NSU_WIFI : NSU_WIRED;
            }
            if (probe >= 0) {
                memset(&ifr, 0, sizeof(ifr));
                nsu_strlcpy(ifr.ifr_name, c->name, sizeof(ifr.ifr_name));
                if (ioctl(probe, SIOCGIFHWADDR, &ifr) == 0)
                    fill_mac(c->mac, (const unsigned char *)ifr.ifr_hwaddr.sa_data);
            }
        }
#endif
        if (!c->mac[0] || (!strcmp(c->mac, "000000000000")))
            continue; /* exclude virtual/tunnel interfaces without a real MAC */
        if (c->connected) {
            if (c->kind == NSU_WIFI)
                links->wifi_connected = 1;
            else if (c->kind == NSU_WIRED)
                links->wired_connected = 1;
        }
        if (!c->ip[0])
            continue;
        NsuAdapter *target = c->kind == NSU_WIFI ? &links->wifi : &links->wired;
        if (target->index && target->index <= c->index)
            continue;
        target->index = c->index;
        nsu_strlcpy(target->name, c->name, sizeof(target->name));
        nsu_strlcpy(target->ip, c->ip, sizeof(target->ip));
        nsu_strlcpy(target->mac, c->mac, sizeof(target->mac));
    }
#ifndef _WIN32
    if (probe >= 0)
        close(probe);
#endif
    return 1;
}

#endif
