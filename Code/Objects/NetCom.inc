; ==================================================================================================
; Title:      NetCom.inc
; Author:     G. Friedrich
; Version:    C.1.4
; Purpose:    ObjAsm object cluster. Support of NetCom objects.
; Links:      - http://www.codeproject.com/KB/IP/jbsocketserver3.aspx
;             - http://msdn.microsoft.com/en-us/library/ms741394(VS.85).aspx
;             - http://msdn.microsoft.com/en-us/library/aa938522.aspx
;             - http://msdn.microsoft.com/en-us/library/aa364510(VS.85).aspx - HTTP API reference
;             - http://msdn.microsoft.com/en-us/library/ms740673(VS.85).aspx   Socks2
;             - http://msdn.microsoft.com/en-us/library/ms738547.aspx          Graceful shutdown
;             - http://msdn.microsoft.com/en-us/library/ms740668(VS.85).aspx   WSA Error codes
;             - http://www.chebucto.ns.ca/~rakerman/port-table.html            Port table
;             - http://www.iana.org/assignments/port-numbers                   IANA official port nbrs
;             - http://support.microsoft.com/kb/196271/EN-US/                  Port number restriction
;             - http://www.microsoft.com/technet/itsolutions/network/deploy/depovg/tcpip2k.asp Implem.
;             - http://rdweb.cns.vt.edu/public/notes/win2k-tcpip.htm           Registry settings
;             - http://msdn.microsoft.com/de-ch/magazine/cc302334(en-us).aspx
;             - http://support.microsoft.com/kb/192800/en                      Important reading IOCP
;             - http://support.microsoft.com/kb/181611/en                      SO_SNDBUF = 0
;             - http://msdn.microsoft.com/en-us/library/ms810434.aspx          IOCP internal descrip.
;             - https://support.microsoft.com/en-nz/help/929851/the-default-dynamic-port-range-for-
;                       tcp-ip-has-changed-in-windows-vista
;
; Notes:      include the following objects in the main asm file using
;               LoadObjects StopWatch
;               LoadObjects NetComAddrCollection
;             and all necessary ancestors not previously included.
;
;             Our typical TCP streaming connections use the 'session global' copy of the
;             RemoteAddr field, stored in NetComConnection. The newly-supported SOCK_SEQPACKET
;             will also use that. But the SOCK_DGRAM, SOCK_RDM and SOCK_RAW will use the
;             'session local' copy of the RemoteAddr field, stored in IOJob.
;             This is because these socket types typically communicate with multiple remote hosts,
;             so we are tagging messages with host ids. This allows us to associate a message with
;             an individual remote host.
;
;             Configure your firewalls according to the "ephemeral port range".
;
;             ServiceNames: look at %WINDIR%\system32\drivers\etc\services
;
;             Version C.1.4, December 2026
;               - Debug macros DbgOutSockMessage, DbgOutComAddrIPV4, DbgNetComAddrIPV4 and
;                 DbgConnection are bitness neutral (buffer in xdi/xsi instead of r14/r15); 32-bit
;                 DEBUG builds assemble again. DbgOutSockMessage: stray "t" after the error code
;                 removed, the message is limited to the rest of the buffer. DbgConnection: the
;                 WriteFA format specifiers used byte 9Dh instead of the trigger character A6h
;                 (no values were shown).
;               - GetAcceptExSockaddrs prototype (NetComConnection.OnAccepted).
;             Version C.1.3, December 2026
;               - NetComConnection: the TLS record handling is done by the TLS context
;                 (TLS_Context.SendData / ProcessReceived); QueueSendTLS and OnReceivedTLS
;                 removed, new ReadReceived (received data for the TLS context) and ShutdownSend
;                 (TCP side of the TLS shutdown).
;             Version C.1.2, November 2026
;               - TLS_Context is included as definition only (VirtualObjects: no code, no
;                 templates) unless the application loaded it before NetCom. NetCom without TLS
;                 links no TLS code. TLS_Connection_Config and TLS_CertValidator are no longer
;                 included by NetCom; the config is applied by TLS_Context.ApplyConfig
;                 (NetComConnection.ApplyTLSConfig removed).
;             Version C.1.1, November 2026
;               - NetComSupervisor: dHandshakeTimeout (TLS initial handshake deadline).
;               - NetComProtocol: dMaxRcvBuffered (receive limit per connection).
;               - NetComConnection: PauseReceive/ResumeReceive (receive flow control), PauseTime.
;               - NetComSupervisor: dRcvPauseTimeout.
;               - NetComEngine.NewAcceptor: a failed NetComConnection.Init (e.g. Allocate) no
;                 longer queues AcceptEx; NetComProtocol.Allocate failure contract documented.
;               - NetComEngine.DiscardConnection: releases a connection without IO in flight
;                 without posting OnDisconnected/OnClosed (ConnectTo error path).
;               - NetComConnection.QueueConnect/QueueAccept: ConnectEx/AcceptEx BOOL result.
;               - NetComConnection: Close/Disconnect/QueueDestroy thread-safe (CritSect),
;                 ReadyToDestroy? used by the supervisor and the worker; non-TLS receive path
;                 fixes (double free on protocol error, receive queued after the protocol).
;               - NetComEngine: ConnectionsApply (no blocking on connections under the pool
;                 lock), LeaveConnection (destroy check also after synthetic completions).
;               - NetComSupervisor: no protocol callbacks while the pool lock is held.
;               - NetComEngine: RetiredListeners (listener memory kept until the workers have
;                 stopped); NetComConnection.OnAccepted re-arms only open listeners.
;               - NetComConnection: TLS error paths abort the connection; NetComEngine:
;                 StartListening reports a failure to queue any acceptor.
;               - NetComConnection: the CritSect is used through pCritSect; NewPartner creates a
;                 connection that shares the CritSect of another one (e.g. both sides of a proxy
;                 pair: one thread at a time per pair, no lock cycles between them).
;               - NetComConnection.dConnectionId, NetComEngine.AcquireConnection/ReleaseConnection:
;                 application threads keep (pointer, ID) instead of a bare pointer and use the
;                 connection only while it is acquired (validated and locked).
;               - NetComProtocol.OnSendQueueLow: called once when the send queue of a connection
;                 has drained to dSndLowWtrMrk after it had reached dSndHighWtrMrk (backpressure).
;             Version C.1.0, October 2017
;               - Initial release.
; ==================================================================================================



;                                   Object relationship
;                                   -------------------
;
;
;
;                         -------------------
;          ------------->|    Application    |<----------
;         |              |-------------------|           |                 Security
;         |              |                   |           |            -------------------
;         |              |                   |    ------------------>|  NetComSupervisor |
;         |              |                   |   |       |           |-------------------|
;         |               -------------------    |    ---------------| pOwner            |
;         |                                      |   |   |           |                   |
;         |                                      |   |   |           |                   |
;         |                                      |   |   |            -------------------
;         |                                      |   |   |
;         |          Server/Client               |   |   |               Functionality
;         |       -------------------            |   |   |            -------------------
;         |   -->|   NetComEngine    |<--------------    |    ------>|  NetComProtocol   |
;         |  |   |-------------------|     |     |       |   |       |-------------------|
;          --|---| pOwner            |     |     |        ---|-------| pOwner            |
;            |   |        pSupervisor|-----------            |       |                   |
;            |   |                   |     |                 |       |                   |
;            |    -------------------      |                 |        -------------------
;            |                             |                 |
;            |                              -----------------|---
;            |                                               |   |
;            |           --------------------                |   |    -------------------
;            |       -->|NetComConnectionPool|        -------|------>|  NetComIOJobPool  |- - -
;            |      |   |--------------------|       |       |   |   |-------------------|     |
;             ------|---| pOwner             |       |       |    ---| pOwner            |
;                   |   |     pIOJobPool     |-------        |       | dBufferSize       |     |
;                   |   |                    |               |       |                   |
;                   |    --------------------                |        -------------------      |
;                   |                                        |
;                   |                                        |                                 |
;                   |                                        |
;                   |           -------------------          |        -------------------      |
;                   |          | NetComConnection  |< - - - -|- - - -|    NetComIOJob    |< - -
;                   |          |-------------------||        |       |-------------------||
;                    ----------| pOwner            |||       |       |                   |||
;                              |         pProtocol |||-------        |                   ||||
;                              |                   |||               |                   |||||
;                               ------------------- ||                ------------------- |||||
;                                ------------------- |                 ------------------- ||||
;                                 -------------------                   ------------------- |||
;                                                                        --------------------||
;                                                                         ------------------- |
;                                                                          -------------------
;
;
; ==================================================================================================


SO_CONNECT_TIME             equ   0700Ch
; SO_EXCLUSIVEADDRUSE

; IO socket operations
IOJOB_ACCEPT                equ   1h
IOJOB_CONNECT               equ   2h
IOJOB_RECV                  equ   3h
IOJOB_SEND                  equ   4h

; IO Job Flag
IOF_JOB_COMPLETED           equ   BIT00     ; Completed

ERROR_BAD_PROTOCOL          equ   -1
ERROR_USER_QUIT             equ   -2

; Protocol commands
PROT_CMD_NONE               equ   0         ; Do nothing
PROT_CMD_DISCONNECT         equ   1         ; Connection disconnect
PROT_CMD_CLOSE              equ   2         ; Connection teardown
PROT_CMD_DESTROY            equ   3         ; Destroy connection object

; NetComConnection flags
NCC_SHUTDOWN_RCV_REMOTE     equ   BIT00
NCC_SHUTDOWN_SND_REMOTE     equ   BIT01
NCC_SHUTDOWN_RCV_LOCAL      equ   BIT02
NCC_SHUTDOWN_SND_LOCAL      equ   BIT03

NCC_DISCONNECTED_LOCAL      equ   NCC_SHUTDOWN_RCV_LOCAL  or NCC_SHUTDOWN_SND_LOCAL
NCC_DISCONNECTED_REMOTE     equ   NCC_SHUTDOWN_RCV_REMOTE or NCC_SHUTDOWN_SND_REMOTE
NCC_DISCONNECTED_SEND       equ   NCC_SHUTDOWN_RCV_REMOTE or NCC_SHUTDOWN_SND_LOCAL
NCC_DISCONNECTED_RECEIVE    equ   NCC_SHUTDOWN_RCV_LOCAL  or NCC_SHUTDOWN_SND_REMOTE

; NetComConnection Lifecycle control
NCC_CLOSED                  equ   BIT04
NCC_QUEUE_DESTROY           equ   BIT05     ; Marked to terminate the connection object
NCC_QUEUE_ACCEPT            equ   BIT06
NCC_ACCEPTED                equ   BIT07
NCC_QUEUE_CONNECT           equ   BIT08
NCC_CONNECTED               equ   BIT09
NCC_BIND                    equ   BIT10
NCC_BOUND                   equ   BIT11
NCC_DONE                    equ   BIT12

; NetComConnection TLS shutdown lifecycle
NCC_TLS_SHUTDOWN_PENDING    equ   BIT13     ; TLS close_notify sent, waiting for the peer
NCC_DISCONNECT_POSTED       equ   BIT14     ; COMPLETION_KEY_DISCONNECTED posted to the IOCP
NCC_DISCONNECTED_DELIVERED  equ   BIT15     ; OnDisconnected delivered to the protocol
NCC_CLOSED_DELIVERED        equ   BIT16     ; OnClosed delivered to the protocol

; NetComConnection Backpressure control
NCC_RCV_PAUSED              equ   BIT24
NCC_SND_PAUSED              equ   BIT25
NCC_SND_QUEUE_HIGH          equ   BIT26     ; Send queue reached dSndHighWtrMrk => OnSendQueueLow follows

; NetCom Error states
NCE_ACCEPT                  equ   BIT27     ; Error happend while accepting
NCE_CONNECT                 equ   BIT28     ; Error happend while connecting
NCE_SEND                    equ   BIT29     ; Error happend while sending
NCE_RECEIVE                 equ   BIT30     ; Error happend while receiving
NCE_UNKNOWN                 equ   BIT31     ; Error happend during an unknown operation

; Error codes
ERROR_BASE = 111111110
AddErrMsg NCE_WINSOCK_INIT_FAILED,          "NetComEngine failed initializing WinSock library"
AddErrMsg NCE_IOCP_INIT_ERROR,              "NetComEngine failed to create an IOCP"
AddErrMsg NCE_THREAD_CREATION_FAILED,       "NetComEngine failed creating a thread"
AddErrMsg NCE_SOCKET_CREATION_FAILED,       "NetComEngine failed to create a socket"
AddErrMsg NCE_LISTENER_BIND_ERROR,          "NetComEngine failed to bind listener socket"
AddErrMsg NCE_LISTENER_DOESNT_LISTEN,       "Listening socked failed to listen"
AddErrMsg NCE_LISTENER_IOCP_BIND_FAILED,    "Failed to bind the listener socket to the IOCP"

AddErrMsg NCCP_OUT_OF_MEMORY,               "Out of memory in NetComConnectionPool"
AddErrMsg NCJP_OUT_OF_MEMORY,               "Out of memory in NetComIOJobPool"

AddErrMsg NCCN_OUT_OF_MEMORY,               "Out of memory in NetComConnection"
AddErrMsg NCCN_DISCONNECTED,                "NetComConnection disconnected"

AddErrMsg NCSP_OUT_OF_MEMORY,               "Out of memory in NetComSvrProtocol"
AddErrMsg NCCN_RCV_LIMIT_EXCEEDED,          "NetComConnection receive limit exceeded"
AddErrMsg NCCN_RCV_PAUSE_TIMEOUT,           "NetComConnection receive pause timeout"

; WSA GUIDs
WSAID_CONNECTEX            GUID {025A207B9h,0DDF3h,04660h,{08Eh,0E9h,076h,0E5h,08Ch,074h,006h,03Eh}}
;WSAID_ACCEPTEX             GUID {0B5367DF1h,0CBACh,011CFh,{095h,0CAh,000h,080h,05Fh,048h,0A1h,092h}}
;WSAID_DISCONNECTEX         GUID {07FDA2E11h,08630h,0436Fh,{0A0h,031h,0F5h,036h,0A6h,0EEh,0C1h,057h}}
;WSAID_GETACCEPTEXSOCKADDRS GUID {0B5367DF2h,0CBACh,011CFh,{095h,0CAh,000h,080h,05Fh,048h,0A1h,092h}}
;WSAID_TRANSMITFILE         GUID {0B5367DF0h,0CBACh,011CFh,{095h,0CAh,000h,080h,05Fh,048h,0A1h,092h}}
;WSAID_TRANSMITPACKETS      GUID {0D9689DA0h,01F90h,011D3h,{099h,071h,000h,0C0h,04Fh,068h,0C8h,076h}}
;WSAID_WSARECVMSG           GUID {0F689D7C8h,06F1Fh,0436Bh,{08Ah,053h,0E5h,04Fh,0E3h,051h,0C3h,022h}}
;WSAID_WSASENDMSG           GUID {0F689D7C8h,06F1Fh,0436Bh,{08Ah,053h,0E5h,04Fh,0E3h,051h,0C3h,022h}}
;WSAID_POLL                 GUID {0D21A53D0h,04C1Ch,011D1h,{085h,010h,000h,0C0h,04Fh,0D7h,0C7h,0C0h}}

SIO_GET_EXTENSION_FUNCTION_POINTER  equ IOC_INOUT or IOC_WS2 or 6

SO_UPDATE_ACCEPT_CONTEXT      equ   700Bh
SO_UPDATE_CONNECT_CONTEXT     equ   7010h

_NETCOMADDR_ struc                          ; Auxiliar structure to get the total size
  union
    SOCKADDR                  {}            ; IPv4
    SOCKADDR_IN               {}            ; IPv4 only
    SOCKADDR_IN6              {}            ; IPv6 only
    SOCKADDR_STORAGE          {}            ; IPv4, IPv6, NetBIOS, infrared or Bluetooth
  ends
_NETCOMADDR_ ends

NETCOMADDR struc                            ; Universal address structure
  wFamily         WORD  ?
  wPort           WORD  ?
  Address         BYTE  sizeof(_NETCOMADDR_) - 2*sizeof(WORD) dup(?)
NETCOMADDR ends
PNETCOMADDR typedef ptr NETCOMADDR


LISTENER struc 4
  hSocket         SOCKET      ?
LISTENER ends
PLISTENER typedef ptr LISTENER

;This structure is not integrated into IOJOB to be able to calculate some offsets
IOJOB_HEADER struc 2
  Ovl             OVERLAPPED  {}            ; Must be always the first structure member!
  wOperation      WORD        ?             ; Operation ID, i.e. IOJOB_RECV
  wFlags          WORD        ?             ; Flags: IOF_JOB_????
  dBytesConsumed  DWORD       ?             ; #bytes currently placed in the buffer
IOJOB_HEADER ends
IOJOB_HEADER_SIZE equ sizeof(IOJOB_HEADER)

IOJOB struc 4
                  IOJOB_HEADER {}
                  SDLL_ITEM   {}            ; Linked list to hold buffers together
  WSABuf          WSABUF      {}
  DataBuffer      BYTE        0 dup(?)      ; The data buffer is placed here
IOJOB ends                                  ;   Minimal size of the buffer must
PIOJOB typedef ptr IOJOB                    ;   be sizeof ACCEPT_DATA

; IOJOB databuffer structure for an IOJOB_ACCEPT operation
ACCEPT_DATA struct 4
  LocalAddr       BYTE        (sizeof(NETCOMADDR) + 16) dup(?)   ; 16 BYTEs added, see AcceptEx
  RemoteAddr      BYTE        (sizeof(NETCOMADDR) + 16) dup(?)   ;   documentation
  pListener       PLISTENER   ?
  pConnection     POINTER     ?
ACCEPT_DATA ends

; Maximum Transmission Unit (MTU) of network hardware in BYTEs
MTU_ETHERNET                  equ   1500
MTU_ETHERNET_JUMBO            equ   9000
MTU_WIFI_80211                equ   2312
MTU_ISDN                      equ   576
MTU_X25                       equ   576
MTU_HYPERCHANNEL              equ   65535

; Maximum Segment Size (MSS) in BYTEs => Application Payload.
; This value can be further reduced if some socket options are enabled.
; Depending on the physical route of the connection, the effective segment size may even be lower.
MSS_ETHERNET_IPV4             equ   MTU_ETHERNET - 40   ; 20 Bytes TCP-Header + 20 Bytes IP-Header
MSS_ETHERNET_IPV6             equ   MTU_ETHERNET - 60   ; 40 Bytes TCP-Header + 20 Bytes IP-Header

if INTERNET_PROTOCOL_VERSION eq 4
  MSS_ETHERNET_IPVX   equ   MSS_ETHERNET_IPV4
else
  MSS_ETHERNET_IPVX   equ   MSS_ETHERNET_IPV6
endif

; Example: MTU=1500, MSS=1460 (Wireshark)
; 1460 bytes TCP payload (MSS)
; + 20 bytes TCP header
; + 20 bytes IP header
; + 4 bytes Ethernet FCS (depends on capture method)
; = 1504 bytes captured

COMPLETION_KEY_VOID           equ   -1      ; Used to purge the connection
COMPLETION_KEY_KILL_WORKER    equ   -2
COMPLETION_KEY_SOCK_ACCEPTED  equ   -3
COMPLETION_KEY_DISCONNECTED   equ   -4      ; Async OnDisconnected via IOCP
COMPLETION_KEY_CLOSED         equ   -5      ; Async OnClosed via IOCP

; NetComEngine.ConnectionsApply actions
NCE_APPLY_CLOSE               equ   0
NCE_APPLY_DESTROY             equ   1
NCE_APPLY_DISCONNECT          equ   2
NCE_APPLY_MAX_PASSES          equ   100     ; Passes (10 ms apart) while connections are busy

AcceptEx proto WIN_STD_CALL_CONV :SOCKET,:SOCKET,:PVOID,:DWORD,:DWORD,:DWORD,:LPDWORD,:LPOVERLAPPED
GetAcceptExSockaddrs proto WIN_STD_CALL_CONV :PVOID,:DWORD,:DWORD,:DWORD,:POINTER,:POINTER,:POINTER,:POINTER
TYPE_CONNECTEX typedef proto :HANDLE, :POINTER, :DWORD, :POINTER, :DWORD, :POINTER, :LPOVERLAPPED
PTYP_CONNECTEX typedef ptr TYPE_CONNECTEX


if TARGET_STR_TYPE eq STR_TYPE_ANSI
  GetHostName equ gethostname
else
  GetHostName equ GetHostNameW
endif

@DefProto DllImport, GetAdaptersAddresses, WIN_STD_CALL_CONV,, <:DWORD, :DWORD, :DWORD, :POINTER, :POINTER>, 20

IP_ADAPTER_UNICAST_ADDRESS struct
  Length_               DWORD     ?
  Flags                 DWORD     ?
  Next                  POINTER   ?
  Address               SOCKET_ADDRESS <>
  PrefixOrigin          DWORD     ?
  SuffixOrigin          DWORD     ?
  DadState              DWORD     ?
  ValidLifetime         DWORD     ?
  PreferredLifetime     DWORD     ?
  LeaseLifetime         DWORD     ?
  OnLinkPrefixLength    BYTE      ?
  _pad                  BYTE      3 dup(?)  ; Alignment
IP_ADAPTER_UNICAST_ADDRESS ends

IP_ADAPTER_ADDRESSES struct
  Length_               DWORD     ?
  IfIndex               DWORD     ?

  Next                  POINTER   ?
  AdapterName           POINTER   ?

  FirstUnicastAddress   POINTER   ?
  FirstAnycastAddress   POINTER   ?
  FirstMulticastAddress POINTER   ?
  FirstDnsServerAddress POINTER   ?

  DnsSuffix             PWSTR     ?
  Description           PWSTR     ?
  FriendlyName          PWSTR     ?

  PhysicalAddress       BYTE      8 dup(?)
  PhysicalAddressLength DWORD     ?

  Flags                 DWORD     ?
  Mtu                   DWORD     ?
  IfType                DWORD     ?
  OperStatus            DWORD     ?

  Ipv6IfIndex           DWORD     ?
  ZoneIndices           DWORD     16 dup(?)

  FirstPrefix           POINTER   ?
IP_ADAPTER_ADDRESSES ends


@DefProto DllImport, GetIpNetTable2, WIN_STD_CALL_CONV,, <:DWORD, :POINTER>, 8
@DefProto DllImport, FreeMibTable, WIN_STD_CALL_CONV,, <:POINTER>, 4

IF_MAX_PHYS_ADDRESS_LENGTH equ  32

MIB_IPNET_ROW2 struct 4
  Address               SOCKADDR_INET <>
  InterfaceIndex        DWORD     ?         ; NET_IFINDEX
  InterfaceLuid         LUID      <>
  PhysicalAddress       UCHAR IF_MAX_PHYS_ADDRESS_LENGTH dup (?)
  PhysicalAddressLength ULONG     ?
  State                 SDWORD    ?         ; NL_NEIGHBOR_STATE
  union
    struct
      IsRouter          BOOLEAN   ?
      IsUnreachable     BOOLEAN   ?
    ends
    Flags               UCHAR     ?
  ends
  union ReachabilityTime
    LastReachable       ULONG     ?
    LastUnreachable     ULONG     ?
  ends
MIB_IPNET_ROW2 ends
PMIB_IPNET_ROW2 typedef ptr MIB_IPNET_ROW2

MIB_IPNET_TABLE2 struct
  NumEntries            DWORD     ?
                        DWORD     ?         ; Alignment 32/64-bit
  Table                 MIB_IPNET_ROW2 0 dup(<>)
MIB_IPNET_TABLE2 ends
PMIB_IPNET_TABLE2 typedef ptr MIB_IPNET_TABLE2


; --------------------------------------------------------------------------------------------------
; Macro:      $htons / $htonl
; Purpose:    Convert a WORD/DWORD to a network port (network byte order = big endian).
; Arguments:  Arg1: Port.

$htons macro Port
  %exitm <((Port and 0ffh) shl 8) or ((Port and 0ff00h) shr 8)>
endm

$htonl macro Port
  %exitm <((Port and 0000000ffh) shl 24) or \
          ((Port and 00000ff00h) shl  8) or \
          ((Port and 000ff0000h) shr  8) or \
          ((Port and 0ff000000h) shr 24)>
endm


; Defaults (can be changed at runtime via your UI/init paths)
TX_HIGH_WM_DEFAULT      equ 1024
TX_LOW_WM_DEFAULT       equ 512
RCV_LIMIT_DEFAULT       equ 1024*1024           ; Max. unconsumed received BYTEs per connection

; --------------------------------------------------------------------------------------------------
; Object:  NetComIOJobPool
; Purpose: Implement a DataPool of IOJobs. An IOJob is a memory chunk with a header structure
;          called IOJOB followed by a data buffer.

Object NetComIOJobPool, NetComIOJobPoolID, DataPool
  RedefineMethod  Done
  RedefineMethod  Init,               POINTER, DWORD, DWORD

  RedefineMethod  NewItem,            WORD
  RedefineMethod  FreeItem,           PIOJOB
  RedefineMethod  Reset
  VirtualMethod   ResetIOJob,         PIOJOB, WORD

  DefineVariable  dBufferSize,        DWORD,            0     ; Payload size of each Item in BYTEs
  DefineVariable  dCount,             DWORD,            0     ; Control value
  DefineVariable  CritSect,           CRITICAL_SECTION, {}
ObjectEnd

; --------------------------------------------------------------------------------------------------
; Object:  NetComConnection
; Purpose: Implement a NetCom connection.

Object NetComConnection, NetComConnectionID, Primer
  VirtualMethod   Admit,              DWORD
  VirtualMethod   Close,              DWORD                   ; Graceful/Abortive disconnection
  VirtualMethod   Disconnect,         DWORD                   ; Gracefull disconnect one or both directions
  RedefineMethod  Done
  RedefineMethod  Init,               POINTER, POINTER        ; -> Owner, -> NetComProtocol
  VirtualMethod   HandleProtocolCmd,  DWORD                   ; Command
  VirtualMethod   FreeRessources

  VirtualMethod   QueueDestroy
  StaticMethod    ReadyToDestroy?                       ; Destruction check (CritSect held)
  StaticMethod    NewPartner,         POINTER           ; -> Protocol; shares this CritSect
  StaticMethod    CheckSndQueueLow                      ; Protocol.OnSendQueueLow when drained

  ;Methods to place IO socket jobs or messages on the IOCP queue
  VirtualMethod   QueueAccept,        PLISTENER               ; -> Listener
  VirtualMethod   QueueConnect,       PNETCOMADDR, PNETCOMADDR; -> RemoteAddr, -> LocalAddr
  VirtualMethod   QueueReceive
  VirtualMethod   QueueSend,          POINTER, DWORD          ; -> Data, Size

  ;Methods to marshal completion notifications
  VirtualMethod   OnAccepted,         PIOJOB
  VirtualMethod   OnConnected,        PIOJOB
  VirtualMethod   OnError,            PIOJOB, DWORD           ; -> IOJob, dError
  VirtualMethod   OnReceived,         PIOJOB
  VirtualMethod   OnSent,             PIOJOB

  ;Methods to (re)issue send/recv jobs
  VirtualMethod   DoRcvIOJob,         PIOJOB
  VirtualMethod   DoSndIOJob,         PIOJOB

  ; Receive limit (NetComProtocol.dMaxRcvBuffered)
  StaticMethod    CheckRcvLimit                         ; Aborts the connection if exceeded

  ; Receive flow control: while paused, no WSARecv is posted => TCP throttles the peer
  StaticMethod    PauseReceive
  StaticMethod    ResumeReceive

  ; TLS internal helpers, called by the TLS context (not intended for external use)
  StaticMethod    QueueSendRaw,       POINTER, DWORD    ; Unencrypted send (non-TLS data, TLS records)
  StaticMethod    FlushPendingTLS                       ; Encrypt+send data queued during handshake
  StaticMethod    ReadReceived,       POINTER, DWORD    ; Received data in order -> buffer (NULL = discard)
  StaticMethod    DeliverPlaintext,   POINTER, DWORD    ; Hand decrypted data to the protocol
  StaticMethod    ShutdownSend,       DWORD, DWORD      ; FIN + OnDisconnected(dResult, dDirection) once

  ;Networking stuff
  DefineVariable  dFlags,             DWORD,            0     ; NCC_xxx
  DefineVariable  ChainItem,          SDLL_ITEM,        {NULL, NULL}  ; Link to other Connections
  DefineVariable  dPendingIOJobs,     DWORD,            0     ; Pending IO jobs
  DefineVariable  dCompletedIOJobs,   DWORD,            0     ; Completed IO jobs, may overflow!
  DefineVariable  RcvIOJobChain,      SDLL_SENTINEL,    {NULL, NULL}  ; Receive IOJob chain
  DefineVariable  pProtocol,          POINTER,          NULL
  DefineVariable  hSocket,            SOCKET,           INVALID_SOCKET
  DefineVariable  LocalAddr,          NETCOMADDR,       {AF_INETX}    ; IP-Addr + Port
  DefineVariable  RemoteAddr,         NETCOMADDR,       {AF_INETX}    ; IP-Addr + Port
  DefineVariable  StartTime,          FILETIME,         {}
  DefineVariable  LastTime,           FILETIME,         {}
  DefineVariable  PauseTime,          FILETIME,         {}    ; Start of the receive pause

  ;Backpressure Metric
  DefineVariable  dSndHighWtrMrk,     DWORD,            TX_HIGH_WM_DEFAULT
  DefineVariable  dSndLowWtrMrk,      DWORD,            TX_LOW_WM_DEFAULT
  DefineVariable  dSndQueuedIOJobs,   DWORD,            0     ; Total queued (in-flight + pending) IOJobs
  DefineVariable  dRcvQueuedIOJobs,   DWORD,            0     ; Number of posted Recv operations (0/1)

  ;Management
  DefineVariable  pTLSContext,        POINTER,          NULL  ; -> TLS_Context or NULL
  DefineVariable  PlaintextChain,     SDLL_SENTINEL,    {NULL, NULL}  ; Decrypted data chain (TLS only)
  DefineVariable  PendingSendChain,   SDLL_SENTINEL,    {NULL, NULL}  ; Plaintext held back until the TLS handshake is complete
  DefineVariable  pData,              POINTER,          NULL  ; -> Data managed by the protocol
  DefineVariable  dDisconnectError,   DWORD,            0     ; Error code for the async OnDisconnected
  DefineVariable  dDisconnectDirection, DWORD,          0     ; Direction for the async OnDisconnected (SD_xxx)
  DefineVariable  CritSect,           CRITICAL_SECTION, {}  ; Own CritSect (Init/Done only)
  DefineVariable  pCritSect,          POINTER,          NULL  ; -> CritSect in use: own or lock owner's
  DefineVariable  pLockOwner,         POINTER,          NULL  ; Partner: connection owning the CritSect
  DefineVariable  dLockUsers,         DWORD,            0     ; Partners using the own CritSect
  DefineVariable  dConnectionId,      DWORD,            0     ; Unique, 0 = destroyed (AcquireConnection)
  DefineVariable  wName,              CHRW,             28 dup(?) ; Used for DebugCenter Wnd Caption
ObjectEnd

; --------------------------------------------------------------------------------------------------
; Object:  NetComConnectionPool
; Purpose: Implement a DataPool of NetComConnections.

Object NetComConnectionPool, NetComConnectionPoolID, DataPool
  RedefineMethod  Done
  RedefineMethod  Init,               POINTER, DWORD, POINTER
  RedefineMethod  NewItem
  RedefineMethod  FreeItem,           $ObjPtr(NetComConnection)
  RedefineMethod  Reset

  DefineVariable  dCount,             DWORD,            0     ; Control value
  DefineVariable  pIOJobPool,         $ObjPtr(NetComIOJobPool),  NULL
  DefineVariable  CritSect,           CRITICAL_SECTION, {}
ObjectEnd

; --------------------------------------------------------------------------------------------------
; Object:  NetComAddrCollection
; Purpose: Implement an WinSockAddr collection.

Object NetComAddrCollection,, SortedDataCollection
  RedefineMethod  Compare,            PNETCOMADDR, PNETCOMADDR
  RedefineMethod  Init,               POINTER, DWORD, DWORD, DWORD
  RedefineMethod  Insert,             POINTER
ObjectEnd

; --------------------------------------------------------------------------------------------------
; Object:  NetComProtocol
; Purpose: NetworkProtocol is a base object from which you can derive your own protocol and
;          application specific objects. You can imagine that this object sits inbetween the main
;          NetComEngine object and your application - it is an 'event sink' - its methods are called
;          by the NetComEngine object. Its main job is to enforce the rules of a network
;          protocol, but it can also be used to alert your application about some important events,
;          for example the completion of a Connect attempt. Your application should create one of
;          these objects instances for each network protocol that you wish to support, and hand such
;          instances to the NetComEngine whenever you call NetComEngine.ConnectTo or
;          NetComEngine.Listen...
;          The NetComEngine object will thereafter marshal completed events to the NetComProtocol
;          derived object you provided on a per NetComConnection basis. This implies that each
;          network session can use a different protocol.

Object NetComProtocol, NetComProtocolID, Primer
  VirtualMethod   Allocate,           $ObjPtr(NetComConnection)
  VirtualMethod   AddToBlackList,     PNETCOMADDR             ; -> NETCOMADDR
  RedefineMethod  Done
  RedefineMethod  Init,               POINTER                 ; -> Owner
  VirtualMethod   IsDataComplete?,    $ObjPtr(NetComConnection), PIOJOB
  VirtualMethod   IsBlackListed?,     PNETCOMADDR             ; -> NETCOMADDR
  VirtualMethod   OnAccepted,         $ObjPtr(NetComConnection)
  VirtualMethod   OnClosed,           $ObjPtr(NetComConnection)
  VirtualMethod   OnConnected,        $ObjPtr(NetComConnection)
  VirtualMethod   OnDisconnected,     $ObjPtr(NetComConnection), DWORD, DWORD
  VirtualMethod   OnError,            $ObjPtr(NetComConnection), PIOJOB, DWORD
  VirtualMethod   OnHandshakeComplete,$ObjPtr(NetComConnection)
  VirtualMethod   OnHandshakeFailed,  $ObjPtr(NetComConnection), DWORD  ; dErrorCode
  VirtualMethod   OnConfigureTLS,     $ObjPtr(NetComConnection)         ; Return: xax -> TLS_Connection_Config or NULL
  VirtualMethod   OnSendQueueLow,     $ObjPtr(NetComConnection)         ; Send queue drained
  VirtualMethod   OnTimeouted,        $ObjPtr(NetComConnection)
  VirtualMethod   ProcessData,        $ObjPtr(NetComConnection), DWORD ; -> NetComConnection, Index
  VirtualMethod   Release,            $ObjPtr(NetComConnection)

  ; If ListeningAddr is set to INADDR_ANY, the server listens on all available network interfaces
  ; Supported service strings are listed here: %WINDIR%\system32\drivers\etc\services
  DefineVariable  ListeningAddr,      NETCOMADDR, {AF_INETX, %$htons(80)}

  ; Timeout in msecs, 0 means no timeout
  DefineVariable  dTimeoutAcp,        DWORD,      0     ; Accept - not implementd yet
  DefineVariable  dTimeoutCon,        DWORD,      0     ; Connect - not implementd yet
  DefineVariable  dTimeoutRcv,        DWORD,      0     ; Receive
  DefineVariable  dTimeoutSnd,        DWORD,      0     ; Send - not implementd yet

  ; Max. number of received BYTEs per connection that the protocol has not consumed yet
  ; (completed IOJobs in RcvIOJobChain + PlaintextChain). Exceeding it aborts the connection and
  ; reports NCCN_RCV_LIMIT_EXCEEDED via OnError. 0 means no limit. Set it to at least the size of
  ; the largest message the protocol has to buffer before it can consume it.
  DefineVariable  dMaxRcvBuffered,    DWORD,      RCV_LIMIT_DEFAULT

  Embed BlackList, NetComAddrCollection                 ; Addr-List that are not allowed to connect
ObjectEnd

; --------------------------------------------------------------------------------------------------
; Object:  NetComEngine
; Purpose: Implement the IOCP core of the NetComEngine.
; Note:    Connections are tracked in a linked list, since they may come from an attack!
;          The supervisor thread should analyse them and eventually close the connections and add
;          the IP addresses to the black list.

Object NetComEngine, NetComEngineID, Primer
  VirtualMethod   ConnectionsClose
  VirtualMethod   ConnectionsDisconnect
  VirtualMethod   ConnectionsDestroy
  StaticMethod    ConnectionsApply,   DWORD                   ; NCE_APPLY_xxx
  StaticMethod    CreateConnection,   POINTER, POINTER        ; -> Protocol, -> lock owner or NULL
  StaticMethod    AcquireConnection,  POINTER, DWORD          ; Application threads: validate + lock
  StaticMethod    ReleaseConnection,  POINTER
  VirtualMethod   ConnectTo,          $ObjPtr(NetComProtocol), PNETCOMADDR, PNETCOMADDR
  StaticMethod    DiscardConnection,  $ObjPtr(NetComConnection)
  RedefineMethod  Done
  RedefineMethod  Init,               POINTER, POINTER, DWORD, DWORD, DWORD
  StaticMethod    LeaveConnection,    $ObjPtr(NetComConnection)
  VirtualMethod   NewConnection,      $ObjPtr(NetComProtocol)
  VirtualMethod   NewAcceptor,        PLISTENER, $ObjPtr(NetComProtocol)
  StaticMethod    WorkerJob
  StaticMethod    Supervisor
  StaticMethod    Startup
  StaticMethod    Shutdown
  VirtualMethod   StartListening,     DWORD, $ObjPtr(NetComProtocol)
  VirtualMethod   StopListening

  DefineVariable  hIOCP,              HANDLE,         0       ; IOCP HANDLE
  DefineVariable  dWorkerCount,       DWORD,          0
  DefineVariable  pSupervisor,        POINTER,        NULL
  DefineVariable  ConnectionChain,    SDLL_SENTINEL,  {NULL, NULL}
  DefineVariable  dBytesIn,           DWORD,          0
  DefineVariable  dBytesOut,          DWORD,          0
  DefineVariable  dRateIn,            DWORD,          0
  DefineVariable  dRateOut,           DWORD,          0
  DefineVariable  pLocalHostName,     PSTRING,        NULL
  DefineVariable  dNextConnectionId,  DWORD,          0       ; Source of NetComConnection.dConnectionId

  Embed ConnectionPool, NetComConnectionPool            ; Pool of NetComConnections
  Embed IOJobPool,      NetComIOJobPool                 ; IOJob Pool
  Embed Listeners,      DataCollection                  ; DataCollection of listening sockets
  Embed RetiredListeners, DataCollection                ; Closed listeners, released in Done
  Embed Workers,        XWCollection                    ; Collection of Worker thread HANDLEs
ObjectEnd

; --------------------------------------------------------------------------------------------------
; Object:  NetComSupervisor
; Purpose: Controls overall status of the NetComEngine

SUPERVISOR_WAITHANDLECOUNT equ 2

Object NetComSupervisor, NetComSupervisorID, Primer
  RedefineMethod  Done
  RedefineMethod  Init,               POINTER                 ; -> NetComEngine
  VirtualMethod   WorkerJob

  DefineVariable  hWorker,            HANDLE,     0
  DefineVariable  WaitHandles,        HANDLE,     SUPERVISOR_WAITHANDLECOUNT dup(0)
  DefineVariable  dCycleTime,         DWORD,      250         ; ms

  ;Connetion inactivity timeout = 0 means no timeout
  DefineVariable  dInactivityTimeout, DWORD,      10*10000000 ; 10 seconds in 100ns units

  ; TLS Shutdown timeout: max wait time for peer close_notify response
  DefineVariable  dTLSShutdownTimeout, DWORD,     5*10000000  ; 5 seconds in 100ns units

  ; TLS handshake timeout: max time from StartTime until the initial handshake is complete.
  ; 0 means no timeout. Counted from StartTime, not from the last activity (slow trickle).
  DefineVariable  dHandshakeTimeout,  DWORD,      15*10000000 ; 15 seconds in 100ns units

  ; Receive pause timeout: max time a connection may stay paused (PauseReceive). A paused
  ; connection is excluded from the inactivity timeout. 0 means no timeout.
  DefineVariable  dRcvPauseTimeout,   DWORD,      60*10000000 ; 60 seconds in 100ns units
ObjectEnd


; ==================================================================================================

if IMPLEMENT

; --------------------------------------------------------------------------------------------------
; Purpose:    Debugging macros

DbgOutSockMessage macro WarningText:req, Error, InfoText
  invoke DbgOutCmd, DBG_CMD_SINGLE_LINE, DbgColorWarning, DbgColorBackground, ??DbgDstWnd
  invoke DbgOutTextA, $OfsCStrA($Esc(<WarningText>)), DbgColorWarning, DbgColorBackground, \
                      DBG_EFFECT_NORMAL, ??DbgDstWnd

  $$Buffersize = 1024
  sub xsp, $$Buffersize                               ;; Reserve a buffer on the stack.
  if TARGET_BITNESS eq 32
    $$BufferOffset = 0
  else
    $$BufferOffset = 28h                              ;; Homing area + 5th argument of DbgOutTextA
  endif
  lea xdi, [xsp + $$BufferOffset]                     ;; Get a POINTER to the output buffer
  invoke wsprintfA, xdi, $OfsCStrA(CRLF, "WSA error code: %li - "), Error
  mov ecx, eax                                        ;; Characters written (zero extended)
  lea xsi, [xdi + xcx]                                ;; xsi -> Append position
  mov eax, $$Buffersize - $$BufferOffset
  sub eax, ecx                                        ;; Remaining buffer size in characters
  invoke NetErr2StrA, Error, xsi, eax                 ;; Get the error message
  .if eax >= 2
    mov CHRA ptr [xsi + xax - 2*sizeof(CHRA)], 0      ;; Remove last CRLF
  .endif
  invoke DbgOutTextA, xdi, DbgColorWarning, DbgColorBackground, DBG_EFFECT_NORMAL, ??DbgDstWnd
  add xsp, $$Buffersize                               ;; Retrieve the string space
  DbgShowTxtInfo InfoText, ??DbgDstWnd
  DbgShowSrcInfo ??DbgDstWnd
  invoke DbgOutCmd, DBG_CMD_SINGLE_LINE, DbgColorWarning, DbgColorBackground, ??DbgDstWnd
endm

DbgSockError macro WarningText:req, Error, InfoText, Dest
  if DEBUGGING
    DbgSaveContext FALSE, Error
    DbgSetDestWnd Dest
    ifb <Error>
      invoke WSAGetLastError
      mov ebx, eax
    endif
    DbgOutSockMessage WarningText, ebx, InfoText
    DbgLoadContext
  endif
endm

DbgOnSockError macro WarningText:req, Error, InfoText, Dest
  if DEBUGGING
    DbgSaveContext FALSE, Error
    DbgSetDestWnd Dest
    ifb <Error>
      invoke WSAGetLastError
      mov ebx, eax
    endif
    .if ebx != NO_ERROR
      DbgOutSockMessage WarningText, ebx, InfoText
    .endif
    DbgLoadContext
  endif
endm

DbgCheckSockReturn macro QuotedWarningText:req, InfoText, Dest
  if DEBUGGING
    .if eax != NO_ERROR
       DbgSockError QuotedWarningText,, InfoText, Dest
    .endif
  endif
endm


; --------------------------------------------------------------------------------------------------
; Macro:      DbgOutComAddrIPV4
; Purpose:    Outputs an IPv4 NETCOMADDR (family, port and address).
; Arguments:  Arg1: NETCOMADDR (memory operand, not based on xsi).
; Note:       Used inside a DbgSaveContext / DbgLoadContext block. xsi must point to a buffer of
;             at least 12 BYTEs; eax, ecx, edx and the volatile registers are changed.

DbgOutComAddrIPV4 macro NetComAddr:req
  invoke DbgOutTextA, $OfsCStrA("Family = "), DbgColorDefaultPre, DbgColorBackground, \
                      DBG_EFFECT_NORMAL, ??DbgDstWnd
  movsx edx, SWORD ptr NetComAddr.NETCOMADDR.wFamily
  invoke sdword2decA, xsi, edx
  invoke DbgOutTextA, xsi, DbgColorDefaultVar, DbgColorBackground, \
                      DBG_EFFECT_NORMAL, ??DbgDstWnd

  invoke DbgOutTextA, $OfsCStrA(", Port = "), DbgColorDefaultPre, DbgColorBackground, \
                      DBG_EFFECT_NORMAL, ??DbgDstWnd
  movzx edx, BYTE ptr NetComAddr.NETCOMADDR.wPort[1]
  mov dh, BYTE ptr NetComAddr.NETCOMADDR.wPort[0]
  invoke udword2decA, xsi, edx
  invoke DbgOutTextA, xsi, DbgColorDefaultVar, DbgColorBackground, \
                      DBG_EFFECT_NORMAL, ??DbgDstWnd

  invoke DbgOutTextA, $OfsCStrA(", IP = "), DbgColorDefaultPre, DbgColorBackground, \
                      DBG_EFFECT_NORMAL, ??DbgDstWnd
  movzx edx, BYTE ptr NetComAddr.NETCOMADDR.Address[0]
  invoke udword2decA, xsi, edx
  invoke DbgOutTextA, xsi, DbgColorDefaultVar, DbgColorBackground, \
                      DBG_EFFECT_NORMAL, ??DbgDstWnd
  invoke DbgOutTextA, $OfsCStrA("."), DbgColorDefaultPre, DbgColorBackground, \
                      DBG_EFFECT_NORMAL, ??DbgDstWnd

  movzx edx, BYTE ptr NetComAddr.NETCOMADDR.Address[1]
  invoke udword2decA, xsi, edx
  invoke DbgOutTextA, xsi, DbgColorDefaultVar, DbgColorBackground, \
                      DBG_EFFECT_NORMAL, ??DbgDstWnd
  invoke DbgOutTextA, $OfsCStrA("."), DbgColorDefaultPre, DbgColorBackground, \
                      DBG_EFFECT_NORMAL, ??DbgDstWnd

  movzx edx, BYTE ptr NetComAddr.NETCOMADDR.Address[2]
  invoke udword2decA, xsi, edx
  invoke DbgOutTextA, xsi, DbgColorDefaultVar, DbgColorBackground, \
                      DBG_EFFECT_NORMAL, ??DbgDstWnd
  invoke DbgOutTextA, $OfsCStrA("."), DbgColorDefaultPre, DbgColorBackground, \
                      DBG_EFFECT_NORMAL, ??DbgDstWnd

  movzx edx, BYTE ptr NetComAddr.NETCOMADDR.Address[3]
  invoke udword2decA, xsi, edx
  invoke DbgOutTextA, xsi, DbgColorDefaultVar, DbgColorBackground, \
                      DBG_EFFECT_NORMAL, ??DbgDstWnd
endm

DbgNetComAddrIPV4 macro NetComAddr:req, InfoText, Dest
  if DEBUGGING
    DbgSaveContext TRUE, NetComAddr
    DbgSetDestWnd Dest
    $$Buffersize = 1024
    sub xsp, $$Buffersize                               ;; Reserve a buffer on the stack.
    if TARGET_BITNESS eq 32
      mov esi, esp                                      ;; Get a POINTER to the output buffer
    else
      lea rsi, [rsp + 28h]                              ;; Get a POINTER to the output buffer
    endif
    DbgOutComAddrIPV4 [xbx]

    add xsp, $$Buffersize                               ;; Restore stack
    DbgShowTxtInfo InfoText, ??DbgDstWnd
    DbgShowSrcInfo ??DbgDstWnd
    DbgLoadContext
  endif
endm

; --------------------------------------------------------------------------------------------------
; Macro:      $NetworkAddressIPv4
; Purpose:    Convert a string to an IPv4 network address (network byte order = big endian).
; Arguments:  Arg1: String (aaa.bbb.ccc.ddd).

$NetworkAddressIPv4 macro StrAddr:req
  $$Addr = 0
  $$Pos1 = 1
  $$Multiplier = 1
  repeat 3
    $$Pos2 InStr $$Pos1, <StrAddr>, <.>
    $$Addr = $$Addr + $$Multiplier * @SubStr(<&StrAddr>, $$Pos1, $$Pos2 - $$Pos1)
    $$Pos1 = $$Pos2 + 1
    $$Multiplier = 256*$$Multiplier
  endm
  $$Addr = $$Addr + $$Multiplier*@SubStr(<&StrAddr>, $$Pos1)
  %exitm <$$Addr>
endm

; --------------------------------------------------------------------------------------------------
; Macro:      DbgConnection
; Purpose:    Shows NetComConnection internal data.
; Arguments:  Arg1: -> NetComConnection.
;             Arg2: Optional information.
;             Arg3: Optional destination Window name.

DBG_COLOR_FORE_CONNECTION equ DbgColorDefaultVar
DBG_COLOR_BACK_CONNECTION equ DbgColorBackground

DbgConnection macro pConnection:req, InfoText, Dest
  if DEBUGGING
    DbgSaveContext FALSE, pConnection
    assume xax:NOTHING, xbx:NOTHING, xcx:NOTHING, xdx:NOTHING, xdi:NOTHING, xsi:NOTHING
    DbgSetDestWnd Dest
    invoke DbgOutCmd, DBG_CMD_SINGLE_LINE, DBG_COLOR_FORE_CONNECTION, DBG_COLOR_BACK_CONNECTION, ??DbgDstWnd
    ifnb <InfoText>
      invoke DbgOutTextA, $OfsCStrA(<InfoText>), DBG_COLOR_FORE_CONNECTION, DBG_COLOR_BACK_CONNECTION, \
                          DBG_EFFECT_NORMAL, ??DbgDstWnd
    endif
    DbgShowSrcInfo ??DbgDstWnd

    $$Buffersize = 1024
    sub xsp, $$Buffersize                               ;; Reserve a buffer on the stack.
    if TARGET_BITNESS eq 32
      mov esi, esp                                      ;; Get a POINTER to the output buffer
    else
      lea rsi, [rsp + 28h]                              ;; Get a POINTER to the output buffer
    endif

    mov xdi, xsi
    WriteFA xdi, "Connection = ¶HXh", xbx
    invoke DbgOutTextA, xsi, DBG_COLOR_FORE_CONNECTION, DBG_COLOR_BACK_CONNECTION, \
                        DBG_EFFECT_NEWLINE, ??DbgDstWnd

    FillStringA [xsi], <Connection flags = >
    lea xdi, [xsi + ??StrLen]
    xor eax, eax
    mov edx, [xbx].$Obj(NetComConnection).dFlags
    mov xcx, 32                                         ;; Bits
  @@:
    rcl edx, 1                                          ;; Set bit in carry flag
    setc al
    add al, "0"
    stosb
    loop @B
    mov DCHRA ptr [xdi], "y"                            ;; Set "y" specifier and ZTC
    invoke DbgOutTextA, xsi, DBG_COLOR_FORE_CONNECTION, DBG_COLOR_BACK_CONNECTION, DBG_EFFECT_NEWLINE, ??DbgDstWnd

    mov xdi, xsi
    WriteFA xdi, "Pending IO-Jobs = ¶UD", [xbx].$Obj(NetComConnection).dPendingIOJobs
    invoke DbgOutTextA, xsi, DBG_COLOR_FORE_CONNECTION, DBG_COLOR_BACK_CONNECTION, \
                        DBG_EFFECT_NEWLINE, ??DbgDstWnd

    mov xdi, xsi
    WriteFA xdi, "Completed IO-Jobs = ¶UD", [xbx].$Obj(NetComConnection).dCompletedIOJobs
    invoke DbgOutTextA, xsi, DBG_COLOR_FORE_CONNECTION, DBG_COLOR_BACK_CONNECTION, \
                        DBG_EFFECT_NEWLINE, ??DbgDstWnd
;    mov xdi, xsi
;    WriteFA xdi, "Receive last time = ¶UD seconds", [xbx].$Obj(NetComConnection).dRcvLstElpsdTime
;    invoke DbgOutTextA, xsi, DBG_COLOR_FORE_CONNECTION, DBG_COLOR_BACK_CONNECTION, \
;                        DBG_EFFECT_NEWLINE, ??DbgDstWnd
;
;    mov xdi, xsi
;    WriteFA xdi, "Protocol = ¶HXh", [xbx].$Obj(NetComConnection).pProtocol
;    invoke DbgOutTextA, xsi, DBG_COLOR_FORE_CONNECTION, DBG_COLOR_BACK_CONNECTION, \
;                        DBG_EFFECT_NEWLINE, ??DbgDstWnd

    mov xdi, xsi
    WriteFA xdi, "Socket Handle = ¶HX ", [xbx].$Obj(NetComConnection).hSocket
    invoke DbgOutTextA, xsi, DBG_COLOR_FORE_CONNECTION, DBG_COLOR_BACK_CONNECTION, \
                        DBG_EFFECT_NEWLINE, ??DbgDstWnd

    DbgOutComAddrIPV4 [xbx].$Obj(NetComConnection).LocalAddr
    invoke DbgOutTextA, $OfsCStrA(", Local address"), DBG_COLOR_FORE_CONNECTION, DBG_COLOR_BACK_CONNECTION, \
                        DBG_EFFECT_NEWLINE, ??DbgDstWnd
    DbgOutComAddrIPV4 [xbx].$Obj(NetComConnection).RemoteAddr
    invoke DbgOutTextA, $OfsCStrA(", Remote address"), DBG_COLOR_FORE_CONNECTION, DBG_COLOR_BACK_CONNECTION, \
                        DBG_EFFECT_NEWLINE, ??DbgDstWnd

    add xsp, $$Buffersize                               ;; Retrieve the string space

    DbgLoadContext
  endif
endm

; ==================================================================================================

; NetCom uses TLS_Context only through instance pointers (virtual methods and data members). An
; application that uses TLS loads TLS_Context before NetCom. Otherwise only its definition is
; included here: no TLS code and no template ends up in the application or in NetCom.lib.
??NetComTlsObj CatStr ??ObjPfx, <TLS_Context>
%ifndef ??NetComTlsObj
  ??NetComMakeTempl = MAKETEMPL                         ; VirtualObjects sets MAKETEMPL = TRUE
  VirtualObjects TLS_Context
  MAKETEMPL = ??NetComMakeTempl
  ??NetComTlsDefsOnly = TRUE                            ; A later TLS_Context load reports an error
endif

include NetComAddrCollection.inc    ; Collection for handling of NETCOMADDR structures
include NetComProtocol.inc          ; Base object for handling of Network Events
include NetComIOJobPool.inc         ; Object for recycling of NetComIOJob objects
include NetComConnection.inc        ; This object represents one TCP/IP network session
include NetComConnectionPool.inc    ; Object for recycling of NetComConnections
include NetComEngine.inc            ; The main IOCP object, and IOCP message handler thread
include NetComSupervisor.inc        ;

; ==================================================================================================

endif

;  State        Who is here    What it means
;  -------------------------------------------
;  CLOSED       Both          No connection
;  LISTEN       Server        Waiting for SYN
;  SYN_SENT     Client        Sent SYN
;  SYN_RECEIVED Server        Got SYN
;  ESTABLISHED  Both          Connected
;  FIN_WAIT_1   Closing side  Sent FIN
;  FIN_WAIT_2   Closing side  FIN acked
;  CLOSE_WAIT   Other side    Received FIN
;  LAST_ACK     Other side    Sent FIN
;  TIME_WAIT    Active closer Cleanup
;  CLOSING      Both          Simultaneous FIN
;
;
;  Mapping WSA calls to TCP states:
;
;  1) Creating a socket
;  WSAStartup(...)
;  socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
;  TCP state: CLOSED
;  At this point the socket exists, but no connection.
;  ________________________________________
;  2) Server side
;  bind + listen -> LISTEN
;  bind(sock, ...);
;  listen(sock, backlog);
;  TCP state: LISTEN
;  The socket is now waiting for incoming connections.
;  ________________________________________
;  accept -> SYN_RECEIVED -> ESTABLISHED
;  clientSock = accept(listenSock, ...);
;  Behind the scenes:
;  Client sends SYN
;  Server enters SYN_RECEIVED
;  Server sends SYN-ACK
;  Client sends ACK
;  TCP state: ESTABLISHED
;  Your accept() only returns once the connection is ESTABLISHED.
;  ________________________________________
;  3) Client side
;  connect -> SYN_SENT -> ESTABLISHED
;  connect(sock, ...);
;  Behind the scenes: SYN_SENT (wait for SYN-ACK) (send ACK)
;  TCP state: ESTABLISHED
;  If successful, connect() returns and the socket is ready.
;  ________________________________________
;  4) Data transfer (ESTABLISHED)
;  send(sock, buf, len, 0);
;  recv(sock, buf, len, 0);
;  TCP state: ESTABLISHED
;  TCP handles segmentation, retransmission, ordering, flow control.
;  ________________________________________
;  5) Half-close with shutdown()
;  shutdown(sock, SD_SEND);   // same as SHUT_WR
;  TCP state: FIN_WAIT_1 -> FIN_WAIT_2
;  You told TCP: "I am done sending, but I can still receive."
;  Peer enters: CLOSE_WAIT
;  ________________________________________
;  6) Full close with closesocket()
;  closesocket(sock);
;  TCP transitions: FIN_WAIT_1 -> FIN_WAIT_2 -> TIME_WAIT -> CLOSED
;  Or on the peer: CLOSE_WAIT -> LAST_ACK -> CLOSED
;  ________________________________________
;  Abortive close (RST)
;  If you do:
;  setsockopt(sock, SOL_SOCKET, SO_LINGER, ...);
;  closesocket(sock);
;  TCP may send: RST
;  Which immediately destroys the connection (no TIME_WAIT).
;  This is an abort, not a graceful close.
;  ________________________________________
;  Error handling via WSA
;  Winsock reports TCP state problems as errors:
;  TCP condition  WSA error
;  Connection reset  WSAECONNRESET
;  Peer closed  recv() returns 0
;  Broken pipe  WSAECONNABORTED
;  Timeout      WSAETIMEDOUT
;  Unreachable  WSAENETUNREACH
;  ________________________________________
;  Common state-related bugs in WSA apps
;  1) CLOSE_WAIT leak
;  You forgot to call closesocket() after peer closed.
;  Symptom: netstat shows tons of CLOSE_WAIT sockets
;  ________________________________________
;  2) TIME_WAIT exhaustion
;  You open/close thousands of short-lived connections.
;  Symptom: Cannot bind() - address already in use
;  ________________________________________
;  3) Sending after shutdown
;  shutdown(sock, SD_SEND);
;  send(sock, ...);   // -> WSAESHUTDOWN
;  ________________________________________
;  Summary
;  WSA Call  TCP State Effect
;  socket()  CLOSED
;  bind()+listen()  LISTEN
;  connect()  SYN_SENT -> ESTABLISHED
;  accept()  SYN_RECEIVED -> ESTABLISHED
;  send()/recv()  ESTABLISHED
;  shutdown(SD_SEND)  FIN_WAIT_1 -> FIN_WAIT_2
;  closesocket()  LAST_ACK / TIME_WAIT
;  SO_LINGER abort  RST



;  Client side                          Server side
;  -----------                          -----------
;
;  [CLOSED]                             [CLOSED]
;     ù                                    ù
;     ù socket()                           ù socket()
;     v                                    ù bind()
;  [CREATED]                               ù listen()
;     ù                                    V
;     ù Associate with IOCP             [LISTENING]
;     v                                    ù
;  [IOCP-BOUND]                            ù Associate listen socket with IOCP
;     ù                                    V
;     ù ConnectEx()                     [ACCEPTING]
;     ù  (pending)                         ù
;     v                                    ù AcceptEx()
;  [CONNECTING]                            ù  (pending)
;     ù                                    V
;     ù IOCP completion                 [ACCEPTED]
;     ù  (success)                         ù
;     V                                    ù IOCP completion
;  [CONNECTED]                             ù
;     ù                                    ù setsockopt(SO_UPDATE_ACCEPT_CONTEXT)
;     ù Post WSARecv()                     V
;     ù Post WSASend()                  [CONNECTED]
;     V                                    ù
;  [ACTIVE I/O]                            ù Post WSARecv()
;     ù                                    ù Post WSASend()
;     ù shutdown(SD_SEND)                  V
;     V                                 [ACTIVE I/O]
;  [HALF-CLOSED]                           ù
;     ù                                    ù recv == 0
;     ù recv returns 0                     V
;     V                                 [PEER-CLOSED]
;  [CLOSING]                               ù
;     ù                                    ù closesocket()
;     ù closesocket()                      ù
;     V                                    V
;  [CLOSED]                             [CLOSED]
;
