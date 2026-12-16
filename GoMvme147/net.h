//
//  net.h
//  Mvme147
//
//  Created by Olivier De Smet on 22/11/2026. & Claude
//
//  Host network engine for the LANCE (macOS / Linux).
//  All functions are called from the emulation thread.
//

#ifndef net_h
#define net_h

#include <stdio.h>
#include "types.h"

//
// Engine choice
//
#define NET_USE_SLIRP                   // libslirp (user-mode NAT), otherwise empty wire

//
// libslirp options ("QEMU-style" network)
//   network 10.0.2.0/24, gateway 10.0.2.2, DNS 10.0.2.3, DHCP from 10.0.2.15
// NET_SLIRP_HOSTNAME, NET_HOSTFWD_TCP and NET_HOSTFWD_UDP are only the defaults of the
// configuration lines of the same names (NetCfg below); the addresses and the other
// options stay compile-time.
//
#define NET_SLIRP_NETWORK   "10.0.2.0"
#define NET_SLIRP_NETMASK   "255.255.255.0"
#define NET_SLIRP_HOST      "10.0.2.2"
#define NET_SLIRP_DHCP      "10.0.2.15"
#define NET_SLIRP_DNS       "10.0.2.3"
#define NET_SLIRP_HOSTNAME  "mvme147"
// #define NET_SLIRP_IPV6                          // IPv6 (fec0::/64) in addition to IPv4
// #define NET_SLIRP_TFTP_PATH "/Users/olivier/MVME/tftp"   // built-in TFTP server
// #define NET_SLIRP_BOOTFILE  "netboot"                         // BOOTP/DHCP file
#define NET_SLIRP_EMU                           // slirp protocol emulation: rewrites the FTP PORT
                                                // command of the guest (active FTP through the NAT,
                                                // e.g. the OS-9 ftp client, which has no passive mode)

//
// Host -> guest port forwarding, defaults of NET_HOSTFWD_TCP / NET_HOSTFWD_UDP:
//   { host port, guest port }, the guest being the NET_SLIRP_DHCP address
//
#define NET_HOSTFWD_TCP     { { 2323, 23 }, { 2222, 22 } }
// #define NET_HOSTFWD_UDP     { { 5353, 53 } }
// #define NET_HOSTFWD_LOCALHOST_ONLY              // listen on 127.0.0.1 only

//
// Capture of all frames (readable with Wireshark / tcpdump -r)
//
// #define NET_PCAP_FILE       "/tmp/mvme147.pcap"

//
// Network settings of the configuration file (read at start-up; a change made by
// Load Config is applied at the next start of the emulator)
//   NET_SLIRP_HOSTNAME  name           host name given to the guest by DHCP
//   NET_HOSTFWD_TCP     h:g[,h:g...]   host port h -> guest port g (no spaces), or "none"
//   NET_HOSTFWD_UDP     h:g[,h:g...]   same for UDP
//
#define NET_FWD_MAX         16

typedef struct { WORD host; WORD guest; } NET_FWD;

typedef struct {
    char    hostname[33];                   // libslirp keeps 32 characters
    int     nTcp, nUdp;
    NET_FWD tcp[NET_FWD_MAX];
    NET_FWD udp[NET_FWD_MAX];
} NET_CONFIG;

extern NET_CONFIG NetCfg;

void Net_ConfigDefaults(void);              // compile-time defaults (initSystemConfig)
bool Net_ConfigLine(const char *word, const char *param);   // true if the keyword is a network one
void Net_ConfigSave(FILE *fd);              // writes the 4 lines (saveSystemConfig)
void Net_ConfigCheck(void);                 // after a config load: warns about changes not applied yet

bool Net_ParseFwd(const char *p, NET_FWD *f, int *n);       // "none" or "h:g[,h:g...]" (no spaces)
void Net_FormatFwd(char *buf, size_t len, const NET_FWD *f, int n);
bool Net_HostnameOk(const char *h);
bool Net_Running(void);                     // engine started (false with NET_OFF or on failure)
bool Net_Pending(void);                     // NetCfg differs from the settings of the running engine

bool Net_Init(void);                        // after the configuration has been read
void Net_Exit(void);

int  Net_Send(const BYTE *frame, int len);  // LANCE -> wire (frame without FCS)
void Net_Poll(void);                        // host sockets and timeouts
int  Net_RxQueued(void);                    // host frames waiting for the LANCE
void Net_RxPump(void);                      // wire -> LANCE (queue)

#endif /* net_h */
