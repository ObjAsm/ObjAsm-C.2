; ==================================================================================================
; Title:      TLS_SChannelContext.inc
; Author:     Kai Liebenau
; Version:    C.2.15
; Purpose:    ObjAsm SChannel/SSPI-based implementation of TLS_Context.
;             Manages SSPI credentials, security contexts, internal reassembly and encryption
;             buffers for TLS record processing.
; Links:      - https://learn.microsoft.com/en-us/windows/win32/secauthn/schannel
;             - https://learn.microsoft.com/en-us/windows/win32/api/sspi/
; Notes:      Requires TLS_Context, TLS_Connection_Config and NetCom to be loaded before this file.
;             Includes TLS_SChannelCredCache.inc (credential cache, compiled into this library).
;             Version C.2.15, December 2026
;               - TLS 1.3 (O2): the credentials are acquired with SCH_CREDENTIALS
;                 (AcquireSChannelHandle in TLS_SChannelCredCache.inc). Before, SChannel never
;                 negotiated TLS 1.3 because of the deprecated SCHANNEL_CRED. A cipher suite
;                 restriction (ALG_IDs) still limits the connection to TLS 1.2.
;               - TLS 1.3 post-handshake messages after our close_notify are passed to SChannel (new
;                 SkipPostHandshake). Before, the data that followed them was lost with
;                 TLS_DECRYPT_ERROR.
;             Version C.2.14
;               - Credential cache (O20 part 2): with a TLS_Connection_Config whose cache is on
;                 (default), ApplyConfig takes the TLS_SChannelCredCache of the config (created on
;                 first use) and the context uses the shared credential handle of its entry
;                 instead of an own AcquireCredentialsHandle per handshake. New StaticMethods
;                 AcquireCredentials and ReleaseCredentials; Done releases the entry, it never
;                 frees a shared handle. Without a config or with the cache off: unchanged.
;             Version C.2.13
;               - New SendData: fragments application data into records of at most
;                 cbMaximumMessage BYTEs, encrypts them and queues every record with
;                 NetComConnection.QueueSendRaw (before: NetComConnection.QueueSendTLS with its
;                 own copy of the IOJob loop). Returns the plaintext BYTEs of the records that
;                 were queued completely. A record that cannot be encrypted or queued completely
;                 breaks the record sequence: state TLS_STATE_ERROR and the connection is aborted
;                 (OnError with TLS_ENCRYPT_ERROR for an encryption failure).
;               - New ProcessReceived: the TLS record state machine of the receive path (handshake
;                 loop, decrypt loop, deferred EXTRA shift, renegotiation, close_notify), moved
;                 from NetComConnection.OnReceivedTLS. The received data is read with
;                 NetComConnection.ReadReceived, the send direction is ended with
;                 NetComConnection.ShutdownSend.
;               - The reassembly buffer fields moved here from TLS_Context; dMaxMessageSize
;                 removed (StreamSizes.cbMaximumMessage is used).
;             Version C.2.12
;               - The server certificate provider receives a checked, lowercase, zero-terminated
;                 copy of the SNI host name (new CopySNIHostname) or NULL if it is invalid; before,
;                 it got a pointer into the reassembly buffer without a terminating zero.
;             Version C.2.11
;               - ApplyConfig reads the config under its shared lock (TLS_Connection_Config
;                 C.2.3, LockRead/UnlockRead) and accesses the fields directly; the getters for
;                 the target name and the cipher suites were removed.
;               - TranslateError returns CHR strings (ANSI or WIDE, like the build); before,
;                 they were always ANSI.
;             Version C.2.10
;               - A ClientHello that AcceptSecurityContext rejects (e.g. SEC_E_ALGORITHM_MISMATCH,
;                 no common protocol or cipher suite) is answered with a fatal alert in clear
;                 (SendRejectAlert: protocol_version or handshake_failure). SChannel returns no
;                 alert token there, the peer saw only the closed connection.
;             Version C.2.9
;               - The cipher suite array is a copy of the context (TLS_Context C.2.7), the config
;                 no longer has to keep it. A restriction that is not available (allocation
;                 failed) ends the credential acquisition with TLS_BUFFER_ALLOC_FAILED.
;               - ApplyConfig also passes a cipher suite restriction without an array.
;               - The target name is freed by TLS_Context.Done.
;               - A TLS record that does not fit into the reassembly buffer ends the handshake or
;                 the connection at once with TLS_RECORD_OVERFLOW (CheckIncompleteRecord). Before,
;                 ISC/ASC/DecryptMessage kept returning SEC_E_INCOMPLETE_MESSAGE and the
;                 connection stalled until the handshake or inactivity timeout.
;             Version C.2.8
;               - TLS 1.2 renegotiation: ProcessHandshakeData passes only the handshake records in
;                 front of the first application data record to ISC/ASC, which would discard it
;                 silently; KeepExtra keeps the data behind them, the receive path reports the
;                 loss (TLS_Context.ClassifyHandshakeData, TLS_RENEGOTIATION_DATA_LOST).
;               - GetNegotiatedProtocol returns the protocol of the last handshake
;                 (SECPKG_ATTR_CONNECTION_INFO).
;               - A rejected peer certificate (ValidatePeer) is answered with a fatal alert that
;                 matches the reason (SendValidationAlert); Shutdown and the alert share
;                 GenerateControlToken.
;             Version C.2.7
;               - A client certificate request of the server no longer aborts the handshake when
;                 there is no provider or it returns no certificate: ISC is repeated with the
;                 current credentials, SChannel sends an empty certificate list and the server
;                 decides (optional client authentication).
;             Version C.2.6
;               - Shutdown applies SCHANNEL_SHUTDOWN also when it answers the peer's close_notify.
;                 Without it, the answer was a renegotiation instead of the close_notify
;                 (AcceptSecurityContext: HelloRequest, InitializeSecurityContext: ClientHello).
;             Version C.2.5
;               - ApplyConfig: transfers a TLS_Connection_Config to the context (moved here from
;                 NetComConnection.ApplyTLSConfig).
;             Version C.2.4
;               - TranslateError strings and comments translated to English.
;             Version C.2.3
;               - ValidatePeer calls TLS_CertValidator.ValidateEx / ValidateClientEx with the
;                 context and the connection, so validators can decide per connection.
;               - Server credentials use SCH_CRED_NO_SYSTEM_MAPPER: SChannel does not try to map
;                 client certificates to Windows accounts (authorization is up to the validator).
;             Version C.2.2
;               - Shutdown checks ApplyControlToken, ISC/ASC and the queued close_notify token and
;                 returns TLS_SHUTDOWN_FAILED (the caller falls back to a TCP shutdown).
;               - SendToken returns whether the token was queued completely.
;               - Decrypt sets bCloseNotifyReceived on SEC_I_CONTEXT_EXPIRED and keeps
;                 TLS_STATE_SHUTDOWN on SEC_I_RENEGOTIATE after our close_notify (half-close).
;             Version C.2.1
;               - bHandshakeDone moved to TLS_Context (used by the NetComSupervisor handshake
;                 timeout).
;             Version C.1.0
;               - Initial release.
; ==================================================================================================


; ==================================================================================================
;    SSPI Structure Definitions (from sspi.h / schannel.h)
;    These are not available in the project's Windows includes and must be defined here.
; ==================================================================================================

ifndef SECPKG_CRED_INBOUND
  SECPKG_CRED_INBOUND       equ   1
endif
ifndef SECPKG_CRED_OUTBOUND
  SECPKG_CRED_OUTBOUND      equ   2
endif
ifndef SCHANNEL_CRED_VERSION
  SCHANNEL_CRED_VERSION     equ   4
endif
ifndef SCH_CREDENTIALS_VERSION
  SCH_CREDENTIALS_VERSION   equ   5
endif
ifndef SCH_CRED_NO_DEFAULT_CREDS
  SCH_CRED_NO_DEFAULT_CREDS equ   00000010h
endif
ifndef SCH_CRED_NO_SYSTEM_MAPPER
  SCH_CRED_NO_SYSTEM_MAPPER equ   00000002h
endif
ifndef SCH_USE_STRONG_CRYPTO
  SCH_USE_STRONG_CRYPTO     equ   00400000h
endif

ifndef SecHandle
  SecHandle struct
    dwLower   POINTER   ?
    dwUpper   POINTER   ?
  SecHandle ends
endif

ifndef CredHandle
  CredHandle typedef SecHandle
endif

ifndef CtxtHandle
  CtxtHandle typedef SecHandle
endif

ifndef SecPkgContext_StreamSizes
  SecPkgContext_StreamSizes struct
    cbHeader          DWORD   ?
    cbTrailer         DWORD   ?
    cbMaximumMessage  DWORD   ?
    cBuffers          DWORD   ?
    cbBlockSize       DWORD   ?
  SecPkgContext_StreamSizes ends
endif

ifndef SCHANNEL_CRED
  SCHANNEL_CRED struct
    dwVersion               DWORD   ?    ; SCHANNEL_CRED_VERSION = 4
    cCreds                  DWORD   ?    ; Number of certificates
    paCred                  POINTER ?    ; Array of PCCERT_CONTEXT
    hRootStore              HANDLE  ?
    cMappers                DWORD   ?
    aphMappers              POINTER ?
    cSupportedAlgs          DWORD   ?
    palgSupportedAlgs       POINTER ?
    grBitEnabledProtocols   DWORD   ?
    dwMinimumCipherStrength DWORD   ?
    dwMaximumCipherStrength DWORD   ?
    dwSessionLifespan       DWORD   ?
    dwFlags                 DWORD   ?
    dwCredFormat            DWORD   ?
  SCHANNEL_CRED ends
endif

ifndef TLS_PARAMETERS
  TLS_PARAMETERS struct
    cAlpnIds                DWORD   ?
    rgstrAlpnIds            POINTER ?    ; Array of UNICODE_STRING
    grbitDisabledProtocols  DWORD   ?    ; SP_PROT_xxx flags of the disabled protocols
    cDisabledCrypto         DWORD   ?
    pDisabledCrypto         POINTER ?    ; Array of CRYPTO_SETTINGS
    dwFlags                 DWORD   ?
  TLS_PARAMETERS ends
endif

ifndef SCH_CREDENTIALS
  SCH_CREDENTIALS struct
    dwVersion               DWORD   ?    ; SCH_CREDENTIALS_VERSION = 5
    dwCredFormat            DWORD   ?
    cCreds                  DWORD   ?    ; Number of certificates
    paCred                  POINTER ?    ; Array of PCCERT_CONTEXT
    hRootStore              HANDLE  ?
    cMappers                DWORD   ?
    aphMappers              POINTER ?
    dwSessionLifespan       DWORD   ?
    dwFlags                 DWORD   ?
    cTlsParameters          DWORD   ?
    pTlsParameters          POINTER ?    ; Array of TLS_PARAMETERS
  SCH_CREDENTIALS ends
endif

ifndef TimeStamp
  TimeStamp typedef QWORD
endif


; ==================================================================================================
;    SSPI Function Prototypes (from secur32.dll / sspicli.dll)
; ==================================================================================================

; SecBuffer types for EncryptMessage / DecryptMessage / Handshake
ifndef SECBUFFER_STREAM_HEADER
  SECBUFFER_STREAM_HEADER     equ   7
endif
ifndef SECBUFFER_DATA
  SECBUFFER_DATA              equ   1
endif
ifndef SECBUFFER_STREAM_TRAILER
  SECBUFFER_STREAM_TRAILER    equ   6
endif
ifndef SECBUFFER_EMPTY
  SECBUFFER_EMPTY             equ   0
endif
ifndef SECBUFFER_EXTRA
  SECBUFFER_EXTRA             equ   5
endif
ifndef SECBUFFER_TOKEN
  SECBUFFER_TOKEN             equ   2
endif
ifndef SECBUFFER_VERSION
  SECBUFFER_VERSION           equ   0
endif

; InitializeSecurityContext request flags (Client)
ifndef ISC_REQ_SEQUENCE_DETECT
  ISC_REQ_SEQUENCE_DETECT     equ   00000008h
endif
ifndef ISC_REQ_REPLAY_DETECT
  ISC_REQ_REPLAY_DETECT       equ   00000004h
endif
ifndef ISC_REQ_CONFIDENTIALITY
  ISC_REQ_CONFIDENTIALITY     equ   00000010h
endif
ifndef ISC_REQ_EXTENDED_ERROR
  ISC_REQ_EXTENDED_ERROR      equ   00004000h
endif
ifndef ISC_REQ_ALLOCATE_MEMORY
  ISC_REQ_ALLOCATE_MEMORY     equ   00000100h
endif
ifndef ISC_REQ_STREAM
  ISC_REQ_STREAM              equ   00008000h
endif
ifndef ISC_REQ_MANUAL_CRED_VALIDATION
  ISC_REQ_MANUAL_CRED_VALIDATION equ 00080000h
endif
ifndef ISC_REQ_USE_SUPPLIED_CREDS
  ISC_REQ_USE_SUPPLIED_CREDS  equ   00000080h
endif

; ISC_RET output flags
ifndef ISC_RET_MUTUAL_AUTH
  ISC_RET_MUTUAL_AUTH         equ   00000002h
endif

; AcceptSecurityContext request flags (Server)
ifndef ASC_REQ_SEQUENCE_DETECT
  ASC_REQ_SEQUENCE_DETECT     equ   00000008h
endif
ifndef ASC_REQ_REPLAY_DETECT
  ASC_REQ_REPLAY_DETECT       equ   00000004h
endif
ifndef ASC_REQ_CONFIDENTIALITY
  ASC_REQ_CONFIDENTIALITY     equ   00000010h
endif
ifndef ASC_REQ_EXTENDED_ERROR
  ASC_REQ_EXTENDED_ERROR      equ   00008000h
endif
ifndef ASC_REQ_ALLOCATE_MEMORY
  ASC_REQ_ALLOCATE_MEMORY     equ   00000100h
endif
ifndef ASC_REQ_STREAM
  ASC_REQ_STREAM              equ   00010000h
endif
ifndef ASC_REQ_MUTUAL_AUTH
  ASC_REQ_MUTUAL_AUTH         equ   00000002h       ;sspi.h (00020000h would be ASC_REQ_INTEGRITY!)
endif

; QueryContextAttributes attribute IDs
ifndef SECPKG_ATTR_STREAM_SIZES
  SECPKG_ATTR_STREAM_SIZES    equ   4
endif
ifndef SECPKG_ATTR_REMOTE_CERT_CONTEXT
  SECPKG_ATTR_REMOTE_CERT_CONTEXT equ 53h
endif

; SChannel shutdown token type
ifndef SCHANNEL_SHUTDOWN
  SCHANNEL_SHUTDOWN           equ   1
endif

; SslGetServerIdentity prototype (SNI extraction from ClientHello)
ifndef __SCHANNEL_INC__
  SslGetServerIdentity proto WIN_STD_CALL_CONV :POINTER, :DWORD, :POINTER, :POINTER, :DWORD
endif

; Security status codes for DecryptMessage / Handshake
ifndef SEC_E_OK
  SEC_E_OK                    equ   00000000h
endif
ifndef SEC_E_INCOMPLETE_MESSAGE
  SEC_E_INCOMPLETE_MESSAGE    equ   80090318h
endif
ifndef SEC_I_CONTINUE_NEEDED
  SEC_I_CONTINUE_NEEDED       equ   00090312h
endif
ifndef SEC_I_RENEGOTIATE
  SEC_I_RENEGOTIATE           equ   00090321h
endif
ifndef SEC_I_CONTEXT_EXPIRED
  SEC_I_CONTEXT_EXPIRED       equ   00090317h
endif
ifndef SEC_I_INCOMPLETE_CREDENTIALS
  SEC_I_INCOMPLETE_CREDENTIALS equ  00090320h
endif

; Additional SECURITY_STATUS codes for TranslateError
ifndef SEC_E_WRONG_PRINCIPAL
  SEC_E_WRONG_PRINCIPAL       equ   80090322h
endif
ifndef SEC_E_UNTRUSTED_ROOT
  SEC_E_UNTRUSTED_ROOT        equ   80090325h
endif
ifndef SEC_E_CERT_EXPIRED
  SEC_E_CERT_EXPIRED          equ   80090328h
endif
ifndef SEC_E_ALGORITHM_MISMATCH
  SEC_E_ALGORITHM_MISMATCH    equ   80090331h
endif
ifndef SEC_E_INSUFFICIENT_MEMORY
  SEC_E_INSUFFICIENT_MEMORY   equ   80090300h
endif
ifndef SEC_E_CERT_UNKNOWN
  SEC_E_CERT_UNKNOWN          equ   80090327h
endif
ifndef SEC_E_NO_CREDENTIALS
  SEC_E_NO_CREDENTIALS        equ   8009030Eh
endif
ifndef E_ACCESSDENIED
  E_ACCESSDENIED              equ   80070005h
endif

ifndef SECPKG_ATTR_CONNECTION_INFO
  SECPKG_ATTR_CONNECTION_INFO equ   5Ah
endif
ifndef SecPkgContext_ConnectionInfo
  SecPkgContext_ConnectionInfo struct
    dwProtocol      DWORD   ?
    aiCipher        DWORD   ?
    dwCipherStrength DWORD  ?
    aiHash          DWORD   ?
    dwHashStrength  DWORD   ?
    aiExch          DWORD   ?
    dwExchStrength  DWORD   ?
  SecPkgContext_ConnectionInfo ends
endif

; Alert control token (ApplyControlToken) and TLS alert numbers (RFC 5246, 7.2)
ifndef SCHANNEL_ALERT
  SCHANNEL_ALERT              equ   2
endif
ifndef SCHANNEL_ALERT_TOKEN
  SCHANNEL_ALERT_TOKEN struct
    dwTokenType     DWORD   ?                   ;SCHANNEL_ALERT
    dwAlertType     DWORD   ?                   ;TLS1_ALERT_WARNING / TLS1_ALERT_FATAL
    dwAlertNumber   DWORD   ?                   ;TLS1_ALERT_xxx
  SCHANNEL_ALERT_TOKEN ends
endif
ifndef TLS1_ALERT_FATAL
  TLS1_ALERT_FATAL                equ   2
endif
ifndef TLS1_ALERT_HANDSHAKE_FAILURE
  TLS1_ALERT_HANDSHAKE_FAILURE    equ   40
endif
ifndef TLS1_ALERT_BAD_CERTIFICATE
  TLS1_ALERT_BAD_CERTIFICATE      equ   42
endif
ifndef TLS1_ALERT_UNSUPPORTED_CERT
  TLS1_ALERT_UNSUPPORTED_CERT     equ   43
endif
ifndef TLS1_ALERT_CERTIFICATE_REVOKED
  TLS1_ALERT_CERTIFICATE_REVOKED  equ   44
endif
ifndef TLS1_ALERT_CERTIFICATE_EXPIRED
  TLS1_ALERT_CERTIFICATE_EXPIRED  equ   45
endif
ifndef TLS1_ALERT_UNKNOWN_CA
  TLS1_ALERT_UNKNOWN_CA           equ   48
endif
ifndef TLS1_ALERT_ACCESS_DENIED
  TLS1_ALERT_ACCESS_DENIED        equ   49
endif
ifndef TLS1_ALERT_PROTOCOL_VERSION
  TLS1_ALERT_PROTOCOL_VERSION     equ   70
endif

; Older protocols in the SP_PROT_xxx mask (SendRejectAlert: lowest allowed version)
ifndef SP_PROT_SSL3_CLIENT
  SP_PROT_SSL3_CLIENT         equ   00000020h
endif
ifndef SP_PROT_SSL3_SERVER
  SP_PROT_SSL3_SERVER         equ   00000010h
endif
ifndef SP_PROT_TLS1_0_CLIENT
  SP_PROT_TLS1_0_CLIENT       equ   00000080h
endif
ifndef SP_PROT_TLS1_0_SERVER
  SP_PROT_TLS1_0_SERVER       equ   00000040h
endif
ifndef SP_PROT_TLS1_1_CLIENT
  SP_PROT_TLS1_1_CLIENT       equ   00000200h
endif
ifndef SP_PROT_TLS1_1_SERVER
  SP_PROT_TLS1_1_SERVER       equ   00000100h
endif

; TLS record layer (RFC 5246, 6.2.1)
TLS_RECORD_ALERT            equ   21
TLS_RECORD_HANDSHAKE        equ   22
TLS_HANDSHAKE_CLIENT_HELLO  equ   1
ifndef CERT_E_UNTRUSTEDROOT
  CERT_E_UNTRUSTEDROOT        equ   800B0109h
endif
ifndef CERT_E_CN_NO_MATCH
  CERT_E_CN_NO_MATCH          equ   800B010Fh
endif

ifndef SecBuffer
  SecBuffer struct
    cbBuffer    DWORD   ?
    BufferType  DWORD   ?
    pvBuffer    POINTER ?
  SecBuffer ends
endif

ifndef SecBufferDesc
  SecBufferDesc struct
    ulVersion   DWORD   ?     ; SECBUFFER_VERSION = 0
    cBuffers    DWORD   ?
    pBuffers    POINTER ?
  SecBufferDesc ends
endif


; ISC_REQ flags combined for client handshake
TLS_CLIENT_ISC_FLAGS equ ISC_REQ_SEQUENCE_DETECT or ISC_REQ_REPLAY_DETECT or \
                         ISC_REQ_CONFIDENTIALITY or ISC_REQ_EXTENDED_ERROR or \
                         ISC_REQ_STREAM or ISC_REQ_MANUAL_CRED_VALIDATION

; ASC_REQ flags combined for server handshake
TLS_SERVER_ASC_FLAGS equ ASC_REQ_SEQUENCE_DETECT or ASC_REQ_REPLAY_DETECT or \
                         ASC_REQ_CONFIDENTIALITY or ASC_REQ_EXTENDED_ERROR or \
                         ASC_REQ_STREAM or ASC_REQ_ALLOCATE_MEMORY


ifndef __SSPI_INC__
ifndef SSPI_PROTOS_DEFINED
  SSPI_PROTOS_DEFINED equ 1
  DeleteSecurityContext proto WIN_STD_CALL_CONV :POINTER
  FreeCredentialsHandle proto WIN_STD_CALL_CONV :POINTER
  AcquireCredentialsHandleA proto WIN_STD_CALL_CONV :POINTER, :POINTER, :DWORD, :POINTER, :POINTER, :POINTER, :POINTER, :POINTER, :POINTER
  AcquireCredentialsHandleW proto WIN_STD_CALL_CONV :POINTER, :POINTER, :DWORD, :POINTER, :POINTER, :POINTER, :POINTER, :POINTER, :POINTER
  InitializeSecurityContextA proto WIN_STD_CALL_CONV :POINTER, :POINTER, :POINTER, :DWORD, :DWORD, :DWORD, :POINTER, :DWORD, :POINTER, :POINTER, :POINTER, :POINTER
  InitializeSecurityContextW proto WIN_STD_CALL_CONV :POINTER, :POINTER, :POINTER, :DWORD, :DWORD, :DWORD, :POINTER, :DWORD, :POINTER, :POINTER, :POINTER, :POINTER
  AcceptSecurityContext proto WIN_STD_CALL_CONV :POINTER, :POINTER, :POINTER, :DWORD, :DWORD, :POINTER, :POINTER, :POINTER, :POINTER
  ApplyControlToken proto WIN_STD_CALL_CONV :POINTER, :POINTER
  QueryContextAttributesA proto WIN_STD_CALL_CONV :POINTER, :DWORD, :POINTER
  QueryContextAttributesW proto WIN_STD_CALL_CONV :POINTER, :DWORD, :POINTER
  FreeContextBuffer proto WIN_STD_CALL_CONV :POINTER
  EncryptMessage proto WIN_STD_CALL_CONV :POINTER, :DWORD, :POINTER, :DWORD
  DecryptMessage proto WIN_STD_CALL_CONV :POINTER, :POINTER, :DWORD, :POINTER

  if TARGET_STR_TYPE eq STR_TYPE_WIDE
    AcquireCredentialsHandle textequ <AcquireCredentialsHandleW>
    InitializeSecurityContext textequ <InitializeSecurityContextW>
    QueryContextAttributes textequ <QueryContextAttributesW>
  else
    AcquireCredentialsHandle textequ <AcquireCredentialsHandleA>
    InitializeSecurityContext textequ <InitializeSecurityContextA>
    QueryContextAttributes textequ <QueryContextAttributesA>
  endif
endif
endif
; Note: pTargetName is always ANSI, therefore the ANSI variants of AcquireCredentialsHandle,
;       InitializeSecurityContext and QueryContextAttributes are called explicitly.

include TLS_SChannelCredCache.inc       ; Credential cache (needs the SSPI definitions above)


; ==================================================================================================
;    Handshake Buffer Constants
; ==================================================================================================

TLS_MAX_RECORD_SIZE         equ   18437     ;5 Header + 16384 max. fragment + 2048 max. expansion (RFC 5246)
TLS_HANDSHAKE_BUFFER_SIZE   equ   TLS_MAX_RECORD_SIZE


; ==================================================================================================
;    TLS_SChannelContext Object Definition
; ==================================================================================================

; --------------------------------------------------------------------------------------------------
; Object:     TLS_SChannelContext
; Purpose:    SChannel/SSPI-based implementation of TLS_Context.
;             Manages the SSPI credential and security context handles of a connection,
;             internal reassembly buffer (receive direction) and encryption buffer
;             (send direction) for TLS record processing.
; Notes:      - Call Init to initialize all variables.
;             - Credentials: with the credential cache of the config (pCredCache) the context
;               uses the shared handle of a TLS_SChannelCredCache entry (pCredEntry) and releases
;               the entry; otherwise it acquires and frees an own handle.
;             - After a successful handshake, call AllocateBuffers to set up internal buffers
;               based on the negotiated StreamSizes.
;             - Call Done or FreeBuffers to release allocated memory.
;             - NetComConnection calls SendData (application data) and ProcessReceived (received
;               data); both use Encrypt, Decrypt and ProcessHandshakeData internally.

Object TLS_SChannelContext, TLS_SChannelContextID, TLS_Context
  RedefineMethod  Init,               POINTER         ; pOwner
  RedefineMethod  Done

  RedefineMethod  Encrypt,            POINTER, DWORD, POINTER, POINTER
  RedefineMethod  Decrypt,            POINTER, DWORD, POINTER, POINTER
  RedefineMethod  ProcessHandshakeData, POINTER, DWORD, POINTER
  RedefineMethod  StartClientHandshake, POINTER
  RedefineMethod  StartServerHandshake, POINTER
  RedefineMethod  Shutdown,           POINTER
  RedefineMethod  GetState
  RedefineMethod  ApplyConfig,        POINTER         ; pTLS_Connection_Config
  RedefineMethod  GetNegotiatedProtocol
  RedefineMethod  SendData,           POINTER, POINTER, DWORD ; pConnection, pData, dDataSize
  RedefineMethod  ProcessReceived,    POINTER         ; pConnection

  VirtualMethod   InitCredentials,    DWORD, POINTER, DWORD  ; dUsage, pSNIHostname, dSNILen
  VirtualMethod   AllocateBuffers
  VirtualMethod   FreeBuffers
  VirtualMethod   TranslateError,     DWORD           ; dSecurityStatus -> xax = -> error string
  StaticMethod    SendToken,          POINTER         ; -> SecBuffer (send + free SSPI token)
  StaticMethod    FreeToken,          POINTER         ; -> SecBuffer (free SSPI token)
  StaticMethod    KeepExtra,          POINTER, POINTER, DWORD ; -> SecBuffer, pData, dDataSize
  StaticMethod    CheckIncompleteRecord, POINTER, DWORD ; pData, dDataSize -> eax = OBJ_OK / TLS_RECORD_OVERFLOW
  StaticMethod    ValidatePeer                        ; -> eax = OBJ_OK / TLS_CERTIFICATE_INVALID
  StaticMethod    GenerateControlToken, POINTER, DWORD, POINTER ; pToken, dTokenSize, -> SecBuffer
  StaticMethod    SendValidationAlert                 ; Fatal alert after ValidatePeer failed
  StaticMethod    SendRejectAlert,    POINTER, DWORD  ; pClientHello, dDataSize (alert in clear)
  StaticMethod    CopySNIHostname,    POINTER, DWORD, POINTER ; pSource, dLength, pDest -> eax = length
  StaticMethod    AbortConnection,    POINTER, DWORD  ; pConnection, dError (0 = no OnError)
  StaticMethod    AcquireCredentials, DWORD, POINTER, POINTER ; dUsage, pSchannelCred, pCertContext -> eax = SECURITY_STATUS
  StaticMethod    ReleaseCredentials
  StaticMethod    SkipPostHandshake                   ; TLS 1.3 post-handshake message after our close_notify

  ; SSPI-Handles
  DefineVariable  hCredential,        CredHandle,     {}  ;Own handle or copy of the cache entry's
  DefineVariable  hSecurityContext,    CtxtHandle,     {}
  DefineVariable  bCredentialValid,   DWORD,          FALSE
  DefineVariable  bContextValid,      DWORD,          FALSE
  DefineVariable  pCredCache,         POINTER,        NULL  ;TLS_SChannelCredCache of the config or NULL
  DefineVariable  pCredEntry,         POINTER,        NULL  ;Entry in use (hCredential is shared) or NULL

  ; TLS state
  DefineVariable  dState,             DWORD,          TLS_STATE_NONE
  DefineVariable  dLastError,         DWORD,          0

  ; Stream sizes (after a successful handshake)
  DefineVariable  StreamSizes,        SecPkgContext_StreamSizes, {}

  ; Reassembly buffer (receive direction): filled by ProcessReceived with
  ; NetComConnection.ReadReceived, consumed by ProcessHandshakeData and Decrypt
  DefineVariable  pReassemblyBuffer,  POINTER,        NULL
  DefineVariable  dReassemblyCapacity, DWORD,         0
  DefineVariable  dReassemblyUsed,    DWORD,          0
  DefineVariable  pDeferredExtra,     POINTER,        NULL  ;Deferred EXTRA shift pointer (set by Decrypt)

  ; Encryption buffer (send direction)
  DefineVariable  pEncryptBuffer,     POINTER,        NULL
  DefineVariable  dEncryptBufferSize, DWORD,          0

  ; Negotiated parameters (after a successful handshake)
  DefineVariable  dNegotiatedProtocol, DWORD,         0
  DefineVariable  dNegotiatedCipher,  DWORD,          0

  ; Client/Server mode flag (set during StartClientHandshake / StartServerHandshake)
  DefineVariable  bIsClient,          DWORD,          FALSE

  ; bHandshakeDone is defined in TLS_Context (TRUE after the first completed handshake)

  ; Stored connection pointer (for handshake callbacks)
  DefineVariable  pConnection,        POINTER,        NULL
ObjectEnd


; ==================================================================================================

if IMPLEMENT

; ==================================================================================================
;    TLS_SChannelContext implementation
; ==================================================================================================

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.Init
; Purpose:    Initializes the TLS_SChannelContext instance.
;             Calls parent TLS_Context.Init, then zeros all SChannel-specific variables.
; Arguments:  Arg1: -> Owner object.
; Return:     Nothing.

Method TLS_SChannelContext.Init, uses xsi, pOwner:POINTER
  SetObject xsi
  ACall xsi.Init, pOwner

  ; Zero SSPI handles
  xor eax, eax
  mov [xsi].hCredential.dwLower, xax
  mov [xsi].hCredential.dwUpper, xax
  mov [xsi].hSecurityContext.dwLower, xax
  mov [xsi].hSecurityContext.dwUpper, xax

  ; Reset validity flags and the credential cache
  mov [xsi].bCredentialValid, FALSE
  mov [xsi].bContextValid, FALSE
  mov [xsi].pCredCache, NULL
  mov [xsi].pCredEntry, NULL

  ; Reset state
  mov [xsi].dState, TLS_STATE_NONE
  mov [xsi].dLastError, 0

  ; Zero StreamSizes
  lea xax, [xsi].StreamSizes
  mov DWORD ptr [xax], 0                               ; cbHeader
  mov DWORD ptr [xax + 4], 0                           ; cbTrailer
  mov DWORD ptr [xax + 8], 0                           ; cbMaximumMessage
  mov DWORD ptr [xax + 12], 0                          ; cBuffers
  mov DWORD ptr [xax + 16], 0                          ; cbBlockSize

  ; Reset buffer pointers and sizes
  mov [xsi].pReassemblyBuffer, NULL
  mov [xsi].dReassemblyCapacity, 0
  mov [xsi].dReassemblyUsed, 0
  mov [xsi].pEncryptBuffer, NULL
  mov [xsi].dEncryptBufferSize, 0
  mov [xsi].pDeferredExtra, NULL

  ; Reset negotiated parameters
  mov [xsi].dNegotiatedProtocol, 0
  mov [xsi].dNegotiatedCipher, 0

  ; Reset client/server mode and connection pointer
  mov [xsi].bIsClient, FALSE
  mov [xsi].bHandshakeDone, FALSE
  mov [xsi].bCloseNotifyReceived, FALSE
  mov [xsi].pConnection, NULL

  ; Set default certificate validator (can be overridden via SetCertValidator)
  lea xax, $ObjTmpl(TLS_DefaultCertValidator)
  mov [xsi].pCertValidator, xax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.Done
; Purpose:    Releases all resources: buffers, SSPI security context, and credentials.
;             Then calls parent Done.
; Arguments:  None.
; Return:     Nothing.

Method TLS_SChannelContext.Done, uses xbx xsi
  SetObject xsi

  ; Free internal buffers
  OCall xsi.FreeBuffers

  ; Delete security context if valid
  .if [xsi].bContextValid != FALSE
    lea xbx, [xsi].hSecurityContext
    invoke DeleteSecurityContext, xbx
    mov [xsi].bContextValid, FALSE
  .endif

  ; Release the credentials (cache entry or own handle)
  OCall xsi.ReleaseCredentials

  ; Call parent Done
  ACall xsi.Done
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.AllocateBuffers
; Purpose:    Ensures that the internal reassembly buffer and encryption buffer are large enough
;             for the current StreamSizes values (cbHeader + cbMaximumMessage + cbTrailer, at
;             least TLS_MAX_RECORD_SIZE).
;             - The reassembly buffer is grown PRESERVING its content (it may already hold
;               data that followed the last handshake message).
;             - Existing buffers that are large enough are reused (no leak on re-handshake).
; Arguments:  None.
; Return:     eax = OBJ_OK on success, TLS_BUFFER_ALLOC_FAILED on failure.
; Notes:      StreamSizes must be filled (e.g. via QueryContextAttributes after handshake)
;             before calling this method.

Method TLS_SChannelContext.AllocateBuffers, uses xbx xsi
  local dRequiredSize:DWORD, pNewBuffer:POINTER

  SetObject xsi

  ; Calculate required size: cbHeader + cbMaximumMessage + cbTrailer (min. TLS_MAX_RECORD_SIZE)
  mov eax, [xsi].StreamSizes.cbHeader
  add eax, [xsi].StreamSizes.cbMaximumMessage
  add eax, [xsi].StreamSizes.cbTrailer
  .if eax < TLS_MAX_RECORD_SIZE
    mov eax, TLS_MAX_RECORD_SIZE
  .endif
  mov dRequiredSize, eax

  ; --- Reassembly buffer: grow if needed, keeping dReassemblyUsed BYTEs ---
  .if [xsi].pReassemblyBuffer == NULL || eax > [xsi].dReassemblyCapacity
    MemAlloc dRequiredSize, MEM_INIT_ZERO
    .if xax == NULL
      mov [xsi].dState, TLS_STATE_ERROR
      mov eax, TLS_BUFFER_ALLOC_FAILED
      jmp @@Exit
    .endif
    mov pNewBuffer, xax
    .if [xsi].pReassemblyBuffer != NULL
      .if [xsi].dReassemblyUsed != 0
        invoke MemClone, pNewBuffer, [xsi].pReassemblyBuffer, [xsi].dReassemblyUsed
      .endif
      MemFree [xsi].pReassemblyBuffer
    .endif
    m2m [xsi].pReassemblyBuffer, pNewBuffer, xax
    m2m [xsi].dReassemblyCapacity, dRequiredSize, eax
  .endif

  ; --- Encryption buffer: (re)allocate only if missing or too small ---
  mov eax, dRequiredSize
  .if [xsi].pEncryptBuffer == NULL || eax > [xsi].dEncryptBufferSize
    .if [xsi].pEncryptBuffer != NULL
      MemFree [xsi].pEncryptBuffer
      mov [xsi].pEncryptBuffer, NULL
      mov [xsi].dEncryptBufferSize, 0
    .endif
    MemAlloc dRequiredSize, MEM_INIT_ZERO
    .if xax == NULL
      mov [xsi].dState, TLS_STATE_ERROR
      mov eax, TLS_BUFFER_ALLOC_FAILED
      jmp @@Exit
    .endif
    mov [xsi].pEncryptBuffer, xax
    m2m [xsi].dEncryptBufferSize, dRequiredSize, eax
  .endif

  ; Success
  mov eax, OBJ_OK

@@Exit:
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.FreeBuffers
; Purpose:    Frees the reassembly and encryption buffers if allocated.
;             Sets pointers to NULL and capacities to 0.
; Arguments:  None.
; Return:     Nothing.

Method TLS_SChannelContext.FreeBuffers, uses xsi
  SetObject xsi

  ; Free reassembly buffer if allocated
  .if [xsi].pReassemblyBuffer != NULL
    MemFree [xsi].pReassemblyBuffer
    mov [xsi].pReassemblyBuffer, NULL
    mov [xsi].dReassemblyCapacity, 0
    mov [xsi].dReassemblyUsed, 0
  .endif

  ; Free encryption buffer if allocated
  .if [xsi].pEncryptBuffer != NULL
    MemFree [xsi].pEncryptBuffer
    mov [xsi].pEncryptBuffer, NULL
    mov [xsi].dEncryptBufferSize, 0
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.GetState
; Purpose:    Returns the current TLS state.
; Arguments:  None.
; Return:     eax = TLS_STATE_xxx constant.

Method TLS_SChannelContext.GetState, uses xsi
  SetObject xsi
  mov eax, [xsi].dState
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.ApplyConfig
; Purpose:    Transfers the settings of a TLS_Connection_Config to this context.
;             Called by NetComConnection (OnConnected on the client side, Admit on the server
;             side) before the handshake starts. Target name, validator, certificate providers
;             and cipher suites are transferred only if they are set (non-NULL); the allowed
;             protocols, the server name check and mutual authentication always.
; Arguments:  Arg1: -> TLS_Connection_Config or NULL (keep the current settings).
; Return:     Nothing.
; Note:       Target name and cipher suites are copied into the context. Validator and
;             certificate providers are referenced: they must outlive the context, because the
;             credentials may be acquired later (server: on the ClientHello, client: on a
;             certificate request).
;             The config is read under its shared lock (LockRead): the context gets one
;             consistent state, and a setter of another thread cannot free the target name or
;             the cipher suite array while they are copied. The owned fields have no getter.
;             Credential cache: with bCredentialCache the context uses the TLS_SChannelCredCache
;             of the config (pCredentialCache). The first context creates it; lock cmpxchg
;             publishes it, because other contexts may read the config at the same time.

Method TLS_SChannelContext.ApplyConfig, uses xbx xdi xsi, pConfig:POINTER
  local pAlgs:POINTER, dCount:DWORD, pCache:POINTER

  SetObject xsi
  mov xbx, pConfig
  .if xbx == NULL
    ExitMethod
  .endif

  OCall xbx::TLS_Connection_Config.LockRead

  ; TargetName (SNI), copied by SetTargetName
  mov xax, [xbx].$Obj(TLS_Connection_Config).pTargetName
  .if xax != NULL
    OCall xsi.SetTargetName, xax
  .endif

  ; Allowed Protocols
  OCall xsi.SetAllowedProtocols, [xbx].$Obj(TLS_Connection_Config).dAllowedProtocols

  ; CertValidator
  mov xax, [xbx].$Obj(TLS_Connection_Config).pCertValidator
  .if xax != NULL
    OCall xsi.SetCertValidator, xax
  .endif

  ; ServerCertProvider
  mov xax, [xbx].$Obj(TLS_Connection_Config).pServerCertProvider
  .if xax != NULL
    OCall xsi.SetServerCertProvider, xax
  .endif

  ; ClientCertProvider
  mov xax, [xbx].$Obj(TLS_Connection_Config).pClientCertProvider
  .if xax != NULL
    OCall xsi.SetClientCertProvider, xax
  .endif

  ; Cipher Suites, copied by SetAllowedCipherSuites (NULL with dCount != 0: restriction not
  ; available, the handshake fails)
  m2m pAlgs, [xbx].$Obj(TLS_Connection_Config).pCipherSuites, xax
  m2m dCount, [xbx].$Obj(TLS_Connection_Config).dCipherSuiteCount, eax
  .if pAlgs != NULL || dCount != 0
    OCall xsi.SetAllowedCipherSuites, pAlgs, dCount
  .endif

  ; VerifyServerName flag
  OCall xsi.SetVerifyServerName, [xbx].$Obj(TLS_Connection_Config).bVerifyServerName

  ; Mutual authentication flag (server side: request + require a client certificate)
  OCall xsi.SetMutualAuth, [xbx].$Obj(TLS_Connection_Config).bMutualAuth

  ; Credential cache of the config (owned by the config, created by the first context)
  .if [xsi].pCredEntry == NULL                          ;Not while an entry is in use
    mov [xsi].pCredCache, NULL
    .if [xbx].$Obj(TLS_Connection_Config).bCredentialCache != FALSE
      mov xax, [xbx].$Obj(TLS_Connection_Config).pCredentialCache
      .if xax == NULL
        New TLS_SChannelCredCache
        .if xax != NULL
          mov xdi, xax
          OCall xdi::TLS_SChannelCredCache.Init, xbx
          xor eax, eax                                  ;Expected: no cache yet
          lock cmpxchg [xbx].$Obj(TLS_Connection_Config).pCredentialCache, xdi
          .if ZERO?
            mov xax, xdi                                ;Ours is the cache of the config now
          .else
            mov pCache, xax                             ;Another context was faster: use its cache
            Destroy xdi
            mov xax, pCache
          .endif
        .endif
      .endif
      mov [xsi].pCredCache, xax
    .endif
  .endif

  OCall xbx::TLS_Connection_Config.UnlockRead
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.Encrypt
; Purpose:    Encrypts plaintext data using SChannel EncryptMessage.
;             Validates that dSize does not exceed cbMaximumMessage (caller is responsible for
;             fragmenting larger payloads). Copies plaintext into the encryption buffer at the
;             correct offset, builds a SecBufferDesc with 4 SecBuffers (STREAM_HEADER, DATA,
;             STREAM_TRAILER, EMPTY), and calls EncryptMessage. On success, ppOutput receives
;             a pointer to pEncryptBuffer and pdOutputSize receives the total encrypted size
;             (header + data + trailer). The caller must copy/send the output before the next
;             Encrypt call, as pEncryptBuffer is reused.
; Arguments:  Arg1: -> Plaintext data.
;             Arg2: Plaintext size in bytes (must be <= cbMaximumMessage).
;             Arg3: -> POINTER to receive encrypted output pointer.
;             Arg4: -> DWORD to receive encrypted output size.
; Return:     eax = OBJ_OK on success, TLS_ENCRYPT_ERROR on failure.

Method TLS_SChannelContext.Encrypt, uses xbx xdi xsi, pPlaintext:POINTER, dSize:DWORD, ppOutput:POINTER, pdOutputSize:POINTER
  local Buffers[4]:SecBuffer
  local BufferDesc:SecBufferDesc

  SetObject xsi

  ; Only an established session can encrypt
  .if [xsi].pEncryptBuffer == NULL || [xsi].dState != TLS_STATE_DATA
    mov eax, TLS_ENCRYPT_ERROR
    jmp @@Exit
  .endif

  ; Validate: dSize must not exceed cbMaximumMessage
  mov eax, dSize
  .if eax > [xsi].StreamSizes.cbMaximumMessage
    mov eax, TLS_ENCRYPT_ERROR
    jmp @@Exit
  .endif

  ; Copy plaintext data to pEncryptBuffer + cbHeader
  mov xdi, [xsi].pEncryptBuffer
  mov eax, [xsi].StreamSizes.cbHeader
  add xdi, xax                                    ; xdi = destination for plaintext
  invoke MemClone, xdi, pPlaintext, dSize          ; Copy plaintext to encryption buffer

  ; Set up SecBufferDesc with 4 SecBuffers
  mov BufferDesc.ulVersion, SECBUFFER_VERSION
  mov BufferDesc.cBuffers, 4
  lea xax, Buffers
  mov BufferDesc.pBuffers, xax

  ; Buffer 0: Stream Header
  m2m Buffers[0 * sizeof SecBuffer].cbBuffer, [xsi].StreamSizes.cbHeader, eax
  mov Buffers[0 * sizeof SecBuffer].BufferType, SECBUFFER_STREAM_HEADER
  m2m Buffers[0 * sizeof SecBuffer].pvBuffer, [xsi].pEncryptBuffer, xax

  ; Buffer 1: Data (plaintext to encrypt)
  m2m Buffers[1 * sizeof SecBuffer].cbBuffer, dSize, eax
  mov Buffers[1 * sizeof SecBuffer].BufferType, SECBUFFER_DATA
  mov Buffers[1 * sizeof SecBuffer].pvBuffer, xdi ; Points to plaintext position in encrypt buffer

  ; Buffer 2: Stream Trailer
  m2m Buffers[2 * sizeof SecBuffer].cbBuffer, [xsi].StreamSizes.cbTrailer, eax
  mov Buffers[2 * sizeof SecBuffer].BufferType, SECBUFFER_STREAM_TRAILER
  ; Trailer position = pEncryptBuffer + cbHeader + dSize
  mov xax, [xsi].pEncryptBuffer
  mov ebx, [xsi].StreamSizes.cbHeader
  add xax, xbx
  mov ebx, dSize
  add xax, xbx
  mov Buffers[2 * sizeof SecBuffer].pvBuffer, xax

  ; Buffer 3: Empty
  mov Buffers[3 * sizeof SecBuffer].cbBuffer, 0
  mov Buffers[3 * sizeof SecBuffer].BufferType, SECBUFFER_EMPTY
  mov Buffers[3 * sizeof SecBuffer].pvBuffer, NULL

  ; Call EncryptMessage(phContext, fQOP, pMessage, MessageSeqNo)
  lea xbx, [xsi].hSecurityContext
  invoke EncryptMessage, xbx, 0, addr BufferDesc, 0

  ; Check result (SEC_E_OK = 0)
  .if eax != 0
    mov [xsi].dLastError, eax
;   DbgWarning "TLS: EncryptMessage failed"
    mov eax, TLS_ENCRYPT_ERROR
    jmp @@Exit
  .endif

  ; Calculate total output size: header + data + trailer
  mov eax, Buffers[0 * sizeof SecBuffer].cbBuffer
  add eax, Buffers[1 * sizeof SecBuffer].cbBuffer
  add eax, Buffers[2 * sizeof SecBuffer].cbBuffer

  ; Store output pointer and size
  mov xbx, ppOutput
  mov xcx, [xsi].pEncryptBuffer
  mov [xbx], xcx                                  ; *ppOutput = pEncryptBuffer
  mov xbx, pdOutputSize
  mov [xbx], eax                                  ; *pdOutputSize = total size

  mov eax, OBJ_OK

@@Exit:
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.Decrypt
; Purpose:    Decrypts ciphertext data using SChannel DecryptMessage with TLS record reassembly.
;             Incoming ciphertext is appended to the internal reassembly buffer, then
;             DecryptMessage is called. On success (SEC_E_OK), the plaintext pointer is returned
;             pointing directly into the reassembly buffer (caller must consume before next call).
;             On SEC_E_INCOMPLETE_MESSAGE, returns 0 bytes (need more data, not an error), unless
;             the record does not fit into the reassembly buffer (TLS_DECRYPT_ERROR, dLastError =
;             TLS_RECORD_OVERFLOW, see CheckIncompleteRecord).
;             On SEC_I_RENEGOTIATE, transitions to TLS_STATE_HANDSHAKE (not after our own
;             close_notify: the state stays TLS_STATE_SHUTDOWN, see below).
;             On SEC_I_CONTEXT_EXPIRED (peer close_notify), transitions to TLS_STATE_SHUTDOWN and
;             sets bCloseNotifyReceived.
;             Also called in TLS_STATE_SHUTDOWN after our close_notify: the peer may send data
;             until its own close_notify (half-close).
;             On any other error, transitions to TLS_STATE_ERROR.
;             SECBUFFER_EXTRA data is moved to the start of the reassembly buffer for the next
;             record (overlap-safe via MemMove).
; Arguments:  Arg1: -> Ciphertext data.
;             Arg2: Ciphertext size in bytes.
;             Arg3: -> POINTER to receive plaintext output (points into reassembly buffer).
;             Arg4: -> DWORD to receive plaintext output size.
; Return:     eax = OBJ_OK on success, TLS_DECRYPT_ERROR on fatal error.
; Notes:      The plaintext pointer returned in ppPlaintext points INTO the reassembly buffer.
;             The caller must consume the plaintext before the next Decrypt call.

Method TLS_SChannelContext.Decrypt, uses xbx xdi xsi, pCiphertext:POINTER, dSize:DWORD, ppPlaintext:POINTER, pdPlaintextSize:POINTER
  local Buffers[4]:SecBuffer
  local BufferDesc:SecBufferDesc
  local dStatus:DWORD

  SetObject xsi

  ; Data is already in the reassembly buffer (read by ProcessReceived).
  ; pCiphertext/dSize point to pReassemblyBuffer/dReassemblyUsed (passed for interface compatibility).
  ; No copy needed - proceed directly to decryption.

  ; --- Set up SecBufferDesc with 4 SecBuffers ---
  mov BufferDesc.ulVersion, SECBUFFER_VERSION
  mov BufferDesc.cBuffers, 4
  lea xax, Buffers
  mov BufferDesc.pBuffers, xax

  ; Buffer[0]: SECBUFFER_DATA with reassembly content
  m2m Buffers[0 * sizeof SecBuffer].cbBuffer, [xsi].dReassemblyUsed, eax
  mov Buffers[0 * sizeof SecBuffer].BufferType, SECBUFFER_DATA
  m2m Buffers[0 * sizeof SecBuffer].pvBuffer, [xsi].pReassemblyBuffer, xax

  ; Buffer[1]: SECBUFFER_EMPTY
  mov Buffers[1 * sizeof SecBuffer].cbBuffer, 0
  mov Buffers[1 * sizeof SecBuffer].BufferType, SECBUFFER_EMPTY
  mov Buffers[1 * sizeof SecBuffer].pvBuffer, NULL

  ; Buffer[2]: SECBUFFER_EMPTY
  mov Buffers[2 * sizeof SecBuffer].cbBuffer, 0
  mov Buffers[2 * sizeof SecBuffer].BufferType, SECBUFFER_EMPTY
  mov Buffers[2 * sizeof SecBuffer].pvBuffer, NULL

  ; Buffer[3]: SECBUFFER_EMPTY
  mov Buffers[3 * sizeof SecBuffer].cbBuffer, 0
  mov Buffers[3 * sizeof SecBuffer].BufferType, SECBUFFER_EMPTY
  mov Buffers[3 * sizeof SecBuffer].pvBuffer, NULL

  ; --- Step 3: Call DecryptMessage(phContext, pMessage, MessageSeqNo, pfQOP) ---
  lea xbx, [xsi].hSecurityContext
  invoke DecryptMessage, xbx, addr BufferDesc, 0, NULL
  mov dStatus, eax

  ; --- Step 4: Handle results ---
  .if dStatus == SEC_E_OK
    ; --- SEC_E_OK: Extract plaintext from SECBUFFER_DATA ---
    ; Scan buffers for SECBUFFER_DATA
    mov xbx, ppPlaintext
    mov POINTER ptr [xbx], NULL                   ; Default: no plaintext found
    mov xbx, pdPlaintextSize
    mov DWORD ptr [xbx], 0

    lea xdi, Buffers
    xor ecx, ecx                                  ; Buffer index
  @@FindData:
    .if ecx >= 4
      jmp @@DataFound
    .endif
    .if [xdi].SecBuffer.BufferType == SECBUFFER_DATA
      ; Found plaintext data
      mov xbx, ppPlaintext
      mov xax, [xdi].SecBuffer.pvBuffer
      mov [xbx], xax                             ; *ppPlaintext = DATA buffer pvBuffer
      mov xbx, pdPlaintextSize
      mov eax, [xdi].SecBuffer.cbBuffer
      mov [xbx], eax                             ; *pdPlaintextSize = DATA buffer cbBuffer
      jmp @@DataFound
    .endif
    add xdi, sizeof SecBuffer
    inc ecx
    jmp @@FindData
  @@DataFound:

    ; Scan buffers for SECBUFFER_EXTRA
    lea xdi, Buffers
    xor ecx, ecx
  @@FindExtra:
    .if ecx >= 4
      ; No EXTRA buffer found - all data consumed
      mov [xsi].dReassemblyUsed, 0
      jmp @@Success
    .endif
    .if [xdi].SecBuffer.BufferType == SECBUFFER_EXTRA
      ; SECBUFFER_EXTRA found: defer the shift - plaintext pointer is still valid in buffer!
      ; Store EXTRA size and source pointer for caller to shift after copying plaintext.
      mov eax, [xdi].SecBuffer.cbBuffer
      mov [xsi].dReassemblyUsed, eax
      ; Do NOT shift here - pPlaintext still points into the buffer!
      ; Caller (ProcessReceived) will call MemShift after copying plaintext.
      m2m [xsi].pDeferredExtra, [xdi].SecBuffer.pvBuffer, xax
      jmp @@Success
    .endif
    add xdi, sizeof SecBuffer
    inc ecx
    jmp @@FindExtra

  @@Success:
    mov eax, OBJ_OK
    jmp @@Exit

  .elseif dStatus == SEC_E_INCOMPLETE_MESSAGE
    ; --- SEC_E_INCOMPLETE_MESSAGE: Need more data ---
    mov xbx, ppPlaintext
    mov POINTER ptr [xbx], NULL
    mov xbx, pdPlaintextSize
    mov DWORD ptr [xbx], 0
    ; A record that does not fit into the buffer never becomes complete: fatal
    OCall xsi.CheckIncompleteRecord, [xsi].pReassemblyBuffer, [xsi].dReassemblyUsed
    .if eax != OBJ_OK
      mov [xsi].dState, TLS_STATE_ERROR
      mov [xsi].dLastError, eax
      mov eax, TLS_DECRYPT_ERROR
      jmp @@Exit
    .endif
    mov eax, OBJ_OK
    jmp @@Exit

  .elseif dStatus == SEC_I_RENEGOTIATE
    ; --- SEC_I_RENEGOTIATE: Transition to handshake state ---
    ;After our close_notify no handshake is started any more: a post-handshake message of the
    ;peer (TLS 1.3 NewSessionTicket, KeyUpdate) is only passed to SChannel (SkipPostHandshake),
    ;the state stays TLS_STATE_SHUTDOWN and decryption goes on until the peer's close_notify.
    .if [xsi].dState != TLS_STATE_SHUTDOWN
      mov [xsi].dState, TLS_STATE_HANDSHAKE
    .endif
    mov xbx, ppPlaintext
    mov POINTER ptr [xbx], NULL
    mov xbx, pdPlaintextSize
    mov DWORD ptr [xbx], 0

    ; Handle SECBUFFER_EXTRA if present
    lea xdi, Buffers
    xor ecx, ecx
  @@FindExtraRenego:
    .if ecx >= 4
      mov [xsi].dReassemblyUsed, 0
      jmp @@RenegoExit
    .endif
    .if [xdi].SecBuffer.BufferType == SECBUFFER_EXTRA
      mov eax, [xdi].SecBuffer.cbBuffer
      mov [xsi].dReassemblyUsed, eax
      invoke MemShift, [xsi].pReassemblyBuffer, [xdi].SecBuffer.pvBuffer, [xsi].dReassemblyUsed
      jmp @@RenegoExit
    .endif
    add xdi, sizeof SecBuffer
    inc ecx
    jmp @@FindExtraRenego
  @@RenegoExit:
    .if [xsi].dState == TLS_STATE_SHUTDOWN
      .ifBitSet [xsi].dNegotiatedProtocol, SP_PROT_TLS1_3
        OCall xsi.SkipPostHandshake
      .endif
    .endif
    mov eax, OBJ_OK
    jmp @@Exit

  .elseif dStatus == SEC_I_CONTEXT_EXPIRED
    ; --- SEC_I_CONTEXT_EXPIRED: Peer close_notify (it initiated, or it answers ours) ---
    mov [xsi].dState, TLS_STATE_SHUTDOWN
    mov [xsi].bCloseNotifyReceived, TRUE
    mov xbx, ppPlaintext
    mov POINTER ptr [xbx], NULL
    mov xbx, pdPlaintextSize
    mov DWORD ptr [xbx], 0
    mov eax, OBJ_OK
    jmp @@Exit

  .else
    ; --- Any other error: Fatal ---
    mov [xsi].dState, TLS_STATE_ERROR
    m2m [xsi].dLastError, dStatus, eax
;   DbgWarning "TLS: DecryptMessage failed"
    mov xbx, ppPlaintext
    mov POINTER ptr [xbx], NULL
    mov xbx, pdPlaintextSize
    mov DWORD ptr [xbx], 0
    mov eax, TLS_DECRYPT_ERROR
    jmp @@Exit
  .endif

@@Exit:
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.SkipPostHandshake
; Purpose:    Passes a TLS 1.3 post-handshake message (NewSessionTicket, KeyUpdate) that arrives after
;             our close_notify to InitializeSecurityContext / AcceptSecurityContext. SChannel needs
;             it: without this call DecryptMessage fails for all data that follows. The state does
;             not change, and an output token (answer to a KeyUpdate) is dropped, because nothing may
;             be sent after the close_notify (RFC 8446, 6.1).
; Arguments:  None. The message is at the start of the reassembly buffer (moved by Decrypt).
; Return:     Nothing. If SChannel rejects the message, the next Decrypt reports the error.

Method TLS_SChannelContext.SkipPostHandshake, uses xbx xdi xsi
  local InBuffers[2]:SecBuffer, InBufferDesc:SecBufferDesc
  local OutBuffer:SecBuffer, OutBufferDesc:SecBufferDesc
  local dwSSPIOutFlags:DWORD, dContextReq:DWORD, tsExpiry:TimeStamp, dStatus:DWORD

  SetObject xsi
  mov InBufferDesc.ulVersion, SECBUFFER_VERSION
  mov InBufferDesc.cBuffers, 2
  lea xax, InBuffers
  mov InBufferDesc.pBuffers, xax
  m2m InBuffers[0 * sizeof SecBuffer].cbBuffer, [xsi].dReassemblyUsed, eax
  mov InBuffers[0 * sizeof SecBuffer].BufferType, SECBUFFER_TOKEN
  m2m InBuffers[0 * sizeof SecBuffer].pvBuffer, [xsi].pReassemblyBuffer, xax
  mov InBuffers[1 * sizeof SecBuffer].cbBuffer, 0
  mov InBuffers[1 * sizeof SecBuffer].BufferType, SECBUFFER_EMPTY
  mov InBuffers[1 * sizeof SecBuffer].pvBuffer, NULL

  mov OutBufferDesc.ulVersion, SECBUFFER_VERSION
  mov OutBufferDesc.cBuffers, 1
  lea xax, OutBuffer
  mov OutBufferDesc.pBuffers, xax
  mov OutBuffer.cbBuffer, 0
  mov OutBuffer.BufferType, SECBUFFER_TOKEN
  mov OutBuffer.pvBuffer, NULL

  lea xbx, [xsi].hCredential
  lea xdi, [xsi].hSecurityContext
  .if [xsi].bIsClient != FALSE
    invoke InitializeSecurityContextA, \
           xbx, \                               ; phCredential
           xdi, \                               ; phContext
           [xsi].pTargetName, \                 ; pszTargetName
           TLS_CLIENT_ISC_FLAGS or ISC_REQ_ALLOCATE_MEMORY, \ ; fContextReq
           0, \                                 ; Reserved1
           0, \                                 ; TargetDataRep
           addr InBufferDesc, \                 ; pInput
           0, \                                 ; Reserved2
           NULL, \                              ; phNewContext
           addr OutBufferDesc, \                ; pOutput
           addr dwSSPIOutFlags, \               ; pfContextAttr
           addr tsExpiry                        ; ptsExpiry
  .else
    mov eax, TLS_SERVER_ASC_FLAGS
    .if [xsi].bMutualAuth != FALSE
      or eax, ASC_REQ_MUTUAL_AUTH
    .endif
    mov dContextReq, eax
    invoke AcceptSecurityContext, \
           xbx, \                               ; phCredential
           xdi, \                               ; phContext
           addr InBufferDesc, \                 ; pInput
           dContextReq, \                       ; fContextReq
           0, \                                 ; TargetDataRep
           NULL, \                              ; phNewContext
           addr OutBufferDesc, \                ; pOutput
           addr dwSSPIOutFlags, \               ; pfContextAttr
           addr tsExpiry                        ; ptsExpiry
  .endif
  mov dStatus, eax
  OCall xsi.FreeToken, addr OutBuffer
  .if dStatus == SEC_E_OK || dStatus == SEC_I_CONTINUE_NEEDED
    lea xbx, InBuffers
    add xbx, sizeof SecBuffer
    OCall xsi.KeepExtra, xbx, [xsi].pReassemblyBuffer, [xsi].dReassemblyUsed
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.SendData
; Purpose:    Sends application data encrypted. Fragments the data into records of at most
;             cbMaximumMessage BYTEs, encrypts each record (Encrypt) and queues it with
;             NetComConnection.QueueSendRaw before the next one is encrypted (the encryption
;             buffer is reused).
;             A record that cannot be encrypted or queued completely breaks the record sequence
;             (its sequence number is used up, the peer would see a broken or missing record):
;             the state becomes TLS_STATE_ERROR, so no further record is sent, and the connection
;             is aborted. An encryption failure is reported with OnError (TLS_ENCRYPT_ERROR); a
;             send failure was reported by NetComConnection already (OnError with the WSA code,
;             out of memory). After Close nothing is aborted.
; Arguments:  Arg1: -> NetComConnection.
;             Arg2: -> Plaintext.
;             Arg3: Plaintext size in BYTEs.
; Return:     eax = Plaintext BYTEs of the records that were queued completely (0 if the state is
;                   not TLS_STATE_DATA).
; Note:       Called with the connection CritSect held (NetComConnection.QueueSend and
;             FlushPendingTLS). NCC_SND_PAUSED is checked by QueueSend.

Method TLS_SChannelContext.SendData, uses xbx xdi xsi, pConnection:POINTER, pData:POINTER, \
                                     dDataSize:DWORD
  local pEncrypted:POINTER, dEncryptedSize:DWORD, dBlockSize:DWORD, dSent:DWORD

  SetObject xsi
  mov dSent, 0
  mov xdi, pConnection                                  ;xdi -> NetComConnection
  .if [xsi].dState == TLS_STATE_DATA && [xsi].StreamSizes.cbMaximumMessage != 0
    mov ebx, dDataSize                                  ;ebx = BYTEs left
    .while ebx != 0
      ; Record size = min(BYTEs left, cbMaximumMessage)
      mov eax, ebx
      .if eax > [xsi].StreamSizes.cbMaximumMessage
        mov eax, [xsi].StreamSizes.cbMaximumMessage
      .endif
      mov dBlockSize, eax
      OCall xsi.Encrypt, pData, dBlockSize, addr pEncrypted, addr dEncryptedSize
      .if eax != OBJ_OK
        mov [xsi].dState, TLS_STATE_ERROR
        OCall xsi.AbortConnection, xdi, TLS_ENCRYPT_ERROR
        .break
      .endif
      ; Queue the record before the next Encrypt overwrites the encryption buffer
      OCall xdi::NetComConnection.QueueSendRaw, pEncrypted, dEncryptedSize
      .if eax != dEncryptedSize
        ; A part of the record or nothing was queued: the record sequence is broken
        mov [xsi].dState, TLS_STATE_ERROR
        .ifBitClr [xdi].$Obj(NetComConnection).dFlags, NCC_CLOSED
          OCall xsi.AbortConnection, xdi, 0             ;Cause reported by NetCom already
        .endif
        .break
      .endif
      mov eax, dBlockSize
      add dSent, eax
      add pData, xax
      sub ebx, eax
    .endw
  .endif
  mov eax, dSent
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.ProcessReceived
; Purpose:    TLS record state machine of the receive path, called by NetComConnection.OnReceived
;             after every completed receive. Cycles until no further progress is possible:
;               1. NetComConnection.ReadReceived moves the completed received data in receive
;                  order into the reassembly buffer, partially if the buffer is nearly full (a
;                  large IOJob can never block the stream).
;               2. Dispatch on the state:
;                  - TLS_STATE_HANDSHAKE: ProcessHandshakeData as long as it consumes data. When
;                    the state becomes TLS_STATE_DATA, the held-back application data is sent
;                    (NetComConnection.FlushPendingTLS) and the data that followed the last
;                    handshake message is decrypted at once.
;                  - TLS_STATE_DATA: Decrypt every complete record, deliver the plaintext
;                    (NetComConnection.DeliverPlaintext), then shift the deferred EXTRA data.
;                    After SEC_I_RENEGOTIATE (TLS 1.2 renegotiation, TLS 1.3 post-handshake
;                    message) ProcessHandshakeData is called once, also with 0 BYTEs.
;                  - TLS_STATE_SHUTDOWN: after our close_notify (NCC_TLS_SHUTDOWN_PENDING) the
;                    peer's data is decrypted and delivered until its close_notify (half-close);
;                    otherwise the data is ignored.
;                  - TLS_STATE_ERROR: the received data is discarded (the error was reported).
;             The peer's close_notify ends the send direction: our close_notify in reply (unless
;             the peer sent a FIN already), then NetComConnection.ShutdownSend. Application data
;             during a TLS 1.2 renegotiation (TLS_RENEGOTIATION_DATA_LOST) and decryption errors
;             (TLS_DECRYPT_ERROR) abort the connection.
; Arguments:  Arg1: -> NetComConnection.
; Return:     Nothing.
; Note:       Called with the connection CritSect held. Protocol callbacks (DeliverPlaintext,
;             OnHandshakeComplete, ...) run inside this method.

Method TLS_SChannelContext.ProcessReceived, uses xdi xsi, pConnection:POINTER
  local pPlaintext:POINTER, dPlaintextSize:DWORD, dShutdownDir:DWORD
  local pFree:POINTER, dFree:DWORD
  local dCopied:DWORD, dBefore:DWORD, bFirstPass:DWORD, dDeliverResult:DWORD

  SetObject xsi
  mov xdi, pConnection                                  ;xdi -> NetComConnection
  mov bFirstPass, TRUE

@@Cycle:
  ; --- Step 1: Read the completed received data into the reassembly buffer ---
  mov dCopied, 0
  .if [xsi].pReassemblyBuffer != NULL
    mov eax, [xsi].dReassemblyCapacity
    sub eax, [xsi].dReassemblyUsed
    .if eax != 0                                        ;Full buffer: process it first
      mov dFree, eax
      mov eax, [xsi].dReassemblyUsed
      add xax, [xsi].pReassemblyBuffer
      mov pFree, xax
      OCall xdi::NetComConnection.ReadReceived, pFree, dFree
      mov dCopied, eax
      add [xsi].dReassemblyUsed, eax
    .endif
  .endif

  ; Stop when a further cycle brought no new data
  .if dCopied == 0 && bFirstPass == FALSE
    jmp @@Done
  .endif
  mov bFirstPass, FALSE

  ; --- Step 2: Process the buffered data based on the TLS state ---
  DbgDec [xsi].dState, "TLS State"
  mov eax, [xsi].dState
  .if eax == TLS_STATE_SHUTDOWN
    ; ISC/ASC cannot process records after the close_notify - no ProcessHandshakeData.
    ; We sent close_notify and wait for the peer's: until then the peer may still send
    ; application data (half-close, RFC 8446 6.1). Keep decrypting; the decrypt loop completes
    ; the shutdown when the peer's close_notify arrives (bCloseNotifyReceived).
    .ifBitSet [xdi].$Obj(NetComConnection).dFlags, NCC_TLS_SHUTDOWN_PENDING
      jmp @@DecryptLoop
    .endif
    ; The peer's close_notify was processed already: data received after it is ignored
    mov [xsi].dReassemblyUsed, 0
    jmp @@Done

  .elseif eax == TLS_STATE_HANDSHAKE
    jmp @@HandshakeLoop

  .elseif eax == TLS_STATE_DATA
    jmp @@DecryptLoop

  .elseif eax == TLS_STATE_ERROR
    ; The error was reported already: discard the received data
    OCall xdi::NetComConnection.ReadReceived, NULL, 0
    mov [xsi].dReassemblyUsed, 0
  .endif
  jmp @@Done                                            ;TLS_STATE_ERROR / TLS_STATE_NONE


  ; ==========================================================================================
  ; Handshake: process all complete handshake messages that are in the reassembly buffer
  ; ==========================================================================================
@@HandshakeLoop:
  mov eax, [xsi].dReassemblyUsed
  .if eax == 0
    jmp @@Cycle                                         ;Need more data
  .endif
  mov dBefore, eax
  ; TLS 1.2 renegotiation: SChannel cannot deliver application data that the peer sends during
  ; the renegotiation handshake (ISC/ASC discard it silently, DecryptMessage refuses it).
  ; End the connection instead of losing data (ClassifyHandshakeData).
  OCall xsi.ClassifyHandshakeData, [xsi].pReassemblyBuffer, dBefore
  .if eax == TLS_HSDATA_APPDATA
    OCall xsi.AbortConnection, xdi, TLS_RENEGOTIATION_DATA_LOST
    jmp @@Done
  .endif
  OCall xsi.ProcessHandshakeData, [xsi].pReassemblyBuffer, [xsi].dReassemblyUsed, xdi

@@AfterHandshakeStep:
  mov eax, [xsi].dState
  .if eax == TLS_STATE_DATA
    ; Handshake complete: send held-back application data, then decrypt what followed
    ; the last handshake message (SECBUFFER_EXTRA was moved to the buffer start)
    OCall xdi::NetComConnection.FlushPendingTLS
    .if [xsi].dState != TLS_STATE_DATA
      jmp @@Done                                        ;Sending failed, connection aborted
    .endif
    jmp @@DecryptLoop
  .elseif eax == TLS_STATE_HANDSHAKE
    mov eax, [xsi].dReassemblyUsed
    .if eax != 0
      .if eax != dBefore
        jmp @@HandshakeLoop                             ;Progress made, more data left
      .endif
      ; No progress: application data of a renegotiation in front ends the connection
      OCall xsi.ClassifyHandshakeData, [xsi].pReassemblyBuffer, dBefore
      .if eax == TLS_HSDATA_APPDATA
        jmp @@HandshakeLoop
      .endif
    .endif
    jmp @@Cycle                                         ;Incomplete message - need more data
  .endif
  jmp @@Done                                            ;Handshake failed (already reported)


  ; ==========================================================================================
  ; Data phase: decrypt all complete TLS records that are in the reassembly buffer
  ; ==========================================================================================
@@DecryptLoop:
  DbgDec [xsi].dReassemblyUsed, "DATA: ResBuf"
  mov eax, [xsi].dReassemblyUsed
  .if eax == 0
    jmp @@Cycle                                         ;No data to process
  .endif
  mov dBefore, eax
  mov [xsi].pDeferredExtra, NULL                        ;Set by Decrypt if EXTRA data follows
  OCall xsi.Decrypt, [xsi].pReassemblyBuffer, [xsi].dReassemblyUsed, \
        addr pPlaintext, addr dPlaintextSize

  .if eax != OBJ_OK
    ; Fatal decrypt error: the TLS stream is unusable => report and abort (a graceful
    ; disconnect left the connection alive until a supervisor timeout)
    OCall xsi.AbortConnection, xdi, TLS_DECRYPT_ERROR
    jmp @@Done
  .endif

  ; Hand the plaintext to the protocol (split into IOJob sized pieces)
  mov dDeliverResult, 0
  .if dPlaintextSize != 0 && pPlaintext != NULL
    OCall xdi::NetComConnection.DeliverPlaintext, pPlaintext, dPlaintextSize
    mov dDeliverResult, eax
  .endif

  ; Execute the deferred EXTRA shift now that the plaintext was consumed.
  ; This must also happen if the record contained no plaintext!
  .if [xsi].pDeferredExtra != NULL
    invoke MemShift, [xsi].pReassemblyBuffer, [xsi].pDeferredExtra, [xsi].dReassemblyUsed
    mov [xsi].pDeferredExtra, NULL
  .endif

  .if dDeliverResult != 0
    jmp @@Done                                          ;Protocol closed the connection
  .endif

  ; Check state transitions signalled by Decrypt
  mov eax, [xsi].dState
  .if eax == TLS_STATE_DATA
    mov eax, [xsi].dReassemblyUsed
    .if eax != 0 && eax != dBefore
      jmp @@DecryptLoop                                 ;More records in the buffer
    .endif
    jmp @@Cycle                                         ;Incomplete record - need more data

  .elseif eax == TLS_STATE_SHUTDOWN
    mov dShutdownDir, SD_RECEIVE
    .ifBitSet [xdi].$Obj(NetComConnection).dFlags, NCC_TLS_SHUTDOWN_PENDING
      ; We initiated the shutdown (half-close)
      .if [xsi].bCloseNotifyReceived == FALSE
        ; Application data before the peer's close_notify: go on like in TLS_STATE_DATA
        mov eax, [xsi].dReassemblyUsed
        .if eax != 0 && eax != dBefore
          jmp @@DecryptLoop                             ;More records in the buffer
        .endif
        jmp @@Cycle                                     ;Need more data
      .endif
      ; The peer answered with its close_notify: complete the TCP-level disconnect
      mov [xsi].dReassemblyUsed, 0                      ;Data after it is ignored
      mov dShutdownDir, SD_SEND                         ;We initiated it
    .else
      ; Peer sent close_notify - respond unless peer already sent FIN (half-close)
      .ifBitClr [xdi].$Obj(NetComConnection).dFlags, NCC_SHUTDOWN_SND_REMOTE
        OCall xsi.Shutdown, xdi                         ;Our own close_notify (RFC 8446)
      .endif
    .endif
    ; TCP FIN and OnDisconnected; clears NCC_TLS_SHUTDOWN_PENDING
    OCall xdi::NetComConnection.ShutdownSend, NO_ERROR, dShutdownDir
    jmp @@Done

  .elseif eax == TLS_STATE_HANDSHAKE
    ; Renegotiation (TLS 1.2) or post-handshake message (TLS 1.3, e.g. NewSessionTicket).
    ; Decrypt moved any EXTRA data to the buffer start. ISC/ASC must be called once even
    ; with 0 BYTEs input (TLS 1.2 renegotiation: generates our ClientHello).
    m2m dBefore, [xsi].dReassemblyUsed, eax
    OCall xsi.ProcessHandshakeData, [xsi].pReassemblyBuffer, [xsi].dReassemblyUsed, xdi
    jmp @@AfterHandshakeStep
  .endif

@@Done:
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.AbortConnection
; Purpose:    Ends a connection whose TLS stream is unusable: reports the error to the protocol
;             (OnError without IOJob), marks the connection for destruction and closes it
;             abortively (a graceful disconnect left it alive until a supervisor timeout).
; Arguments:  Arg1: -> NetComConnection.
;             Arg2: Error code for NetComProtocol.OnError, 0 = reported already.
; Return:     Nothing.

Method TLS_SChannelContext.AbortConnection, uses xbx xdi, pConnection:POINTER, dError:DWORD
  mov xbx, pConnection
  .if dError != 0
    mov xdi, [xbx].$Obj(NetComConnection).pProtocol
    OCall xdi::NetComProtocol.OnError, xbx, NULL, dError
  .endif
  OCall xbx::NetComConnection.QueueDestroy
  OCall xbx::NetComConnection.Close, TRUE
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.SendToken
; Purpose:    Sends an SSPI output token (handshake message, alert or shutdown token) unencrypted
;             to the peer and releases the SSPI allocated memory.
; Arguments:  Arg1: -> SecBuffer (pvBuffer allocated by SSPI or NULL).
; Return:     eax = TRUE if the token was queued completely or there was none, FALSE if it could
;             not be sent (no connection, connection closed, out of memory).
;             The SecBuffer is reset (pvBuffer = NULL, cbBuffer = 0).

Method TLS_SChannelContext.SendToken, uses xbx xdi xsi, pSecBuf:POINTER
  SetObject xsi
  mov xbx, pSecBuf
  mov edi, TRUE
  .if [xbx].SecBuffer.pvBuffer != NULL
    .if [xbx].SecBuffer.cbBuffer != 0
      mov edi, FALSE
      .if [xsi].pConnection != NULL
        OCall [xsi].pConnection::NetComConnection.QueueSendRaw, \
              [xbx].SecBuffer.pvBuffer, [xbx].SecBuffer.cbBuffer
        .if eax == [xbx].SecBuffer.cbBuffer
          mov edi, TRUE
        .endif
      .endif
    .endif
    invoke FreeContextBuffer, [xbx].SecBuffer.pvBuffer
    mov [xbx].SecBuffer.pvBuffer, NULL
    mov [xbx].SecBuffer.cbBuffer, 0
  .endif
  mov eax, edi
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.FreeToken
; Purpose:    Releases an SSPI output token without sending it.
; Arguments:  Arg1: -> SecBuffer.
; Return:     Nothing.

Method TLS_SChannelContext.FreeToken, uses xbx, pSecBuf:POINTER
  mov xbx, pSecBuf
  .if [xbx].SecBuffer.pvBuffer != NULL
    invoke FreeContextBuffer, [xbx].SecBuffer.pvBuffer
    mov [xbx].SecBuffer.pvBuffer, NULL
    mov [xbx].SecBuffer.cbBuffer, 0
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.KeepExtra
; Purpose:    Keeps the data that ISC/ASC did not consume: the unconsumed input (SECBUFFER_EXTRA)
;             and the data behind the input (TLS 1.2 renegotiation: application data that was
;             not passed to ISC/ASC). Moves it to the start of the reassembly buffer and sets
;             dReassemblyUsed; 0 if everything was consumed.
; Arguments:  Arg1: -> SecBuffer that may have become SECBUFFER_EXTRA (InBuffers[1]).
;             Arg2: -> Input data passed to ISC/ASC (= start of the reassembly buffer).
;             Arg3: Input data size (<= dReassemblyUsed).
; Return:     Nothing.
; Note:       Must be called BEFORE AllocateBuffers may reallocate the reassembly buffer.

Method TLS_SChannelContext.KeepExtra, uses xbx xsi, pExtraBuf:POINTER, pData:POINTER, dDataSize:DWORD
  SetObject xsi
  mov ecx, [xsi].dReassemblyUsed
  sub ecx, dDataSize                                    ;ecx = BYTEs behind the input
  xor eax, eax
  mov xbx, pExtraBuf
  .if [xbx].SecBuffer.BufferType == SECBUFFER_EXTRA
    mov eax, [xbx].SecBuffer.cbBuffer                   ;eax = unconsumed input
  .endif
  add ecx, eax
  mov [xsi].dReassemblyUsed, ecx                        ;BYTEs to keep
  .if ecx != 0
    ; The data to keep starts at (pData + dDataSize - unconsumed input)
    mov edx, dDataSize
    sub edx, eax
    add xdx, pData
    invoke MemShift, [xsi].pReassemblyBuffer, xdx, [xsi].dReassemblyUsed
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.CheckIncompleteRecord
; Purpose:    Called on SEC_E_INCOMPLETE_MESSAGE: checks whether the buffered data can still become
;             complete. SChannel consumes complete records one by one, also a handshake message
;             that spans several records (tested with a 24 KB Certificate message), so only the
;             first incomplete record has to fit into the reassembly buffer. A record whose length
;             field exceeds the buffer (TLS maximum: 5 + 16384 + 2048 BYTEs) never becomes
;             complete: SChannel keeps asking for more data and the connection would stall until
;             the handshake or inactivity timeout.
; Arguments:  Arg1: -> Data (start of the reassembly buffer).
;             Arg2: Data size in BYTEs.
; Return:     eax = OBJ_OK: wait for more data.
;                   TLS_RECORD_OVERFLOW: the data can never become complete.

Method TLS_SChannelContext.CheckIncompleteRecord, uses xbx xsi, pData:POINTER, dDataSize:DWORD
  SetObject xsi
  mov eax, dDataSize
  .if eax >= [xsi].dReassemblyCapacity                  ;Full buffer, still incomplete
    mov eax, TLS_RECORD_OVERFLOW
    ExitMethod
  .endif
  mov xbx, pData
  xor ecx, ecx                                          ;ecx = offset of the current record
  .while TRUE
    mov eax, dDataSize
    sub eax, ecx
    .break .if eax < 5                                  ;Incomplete record header
    movzx edx, BYTE ptr [xbx + xcx + 3]                 ;Record length (big endian)
    shl edx, 8
    mov dl, BYTE ptr [xbx + xcx + 4]
    add edx, 5                                          ;+ record header
    .if edx > eax                                       ;First incomplete record
      add edx, ecx                                      ;edx = end offset of this record
      .if edx > [xsi].dReassemblyCapacity
        mov eax, TLS_RECORD_OVERFLOW
        ExitMethod
      .endif
      .break
    .endif
    add ecx, edx
  .endw
  mov eax, OBJ_OK
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.ValidatePeer
; Purpose:    Validates the peer certificate after a completed handshake. Fails closed:
;             - Client: a server certificate and a validator are mandatory (SChannel does not
;               validate anything itself because of ISC_REQ_MANUAL_CRED_VALIDATION). If
;               bVerifyServerName is set, a target name is mandatory, too.
;             - Server: only with bMutualAuth. Then a client certificate and a validator are
;               mandatory; the certificate is checked with TLS_CertValidator.ValidateClientEx.
;             The validator gets the context and the connection (ValidateEx / ValidateClientEx;
;             the base implementations forward to Validate / ValidateClient).
; Arguments:  None.
; Return:     eax = OBJ_OK or TLS_CERTIFICATE_INVALID (reason in dLastError).

Method TLS_SChannelContext.ValidatePeer, uses xbx xsi
  local pCertContext:POINTER, dResult:DWORD

  SetObject xsi
  mov pCertContext, NULL
  mov dResult, TLS_CERTIFICATE_INVALID

  .if [xsi].bIsClient == FALSE
    ; --- Server side ---
    .if [xsi].bMutualAuth == FALSE
      mov dResult, OBJ_OK                               ;No client certificate requested
      jmp @@Exit
    .endif
  .endif

  ; A validator is mandatory
  .if [xsi].pCertValidator == NULL
    mov [xsi].dLastError, CERT_E_UNTRUSTEDROOT
    jmp @@Exit
  .endif

  ; Get the peer certificate (it MUST exist)
  lea xbx, [xsi].hSecurityContext
  invoke QueryContextAttributesA, xbx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, addr pCertContext
  .if eax != SEC_E_OK
    mov [xsi].dLastError, eax
    mov pCertContext, NULL
    jmp @@Exit
  .endif
  .if pCertContext == NULL
    mov [xsi].dLastError, SEC_E_CERT_UNKNOWN
    jmp @@Exit
  .endif

  mov xbx, [xsi].pConnection                            ;Register: avoids a memory to stack move
  .if [xsi].bIsClient != FALSE
    ; --- Client side: validate the server certificate ---
    .if [xsi].bVerifyServerName != FALSE
      .if [xsi].pTargetName == NULL
        ; Hostname check requested, but no hostname known => fail closed
        mov [xsi].dLastError, CERT_E_CN_NO_MATCH
        jmp @@Exit
      .endif
      OCall [xsi].pCertValidator::TLS_CertValidator.ValidateEx, pCertContext, \
                                                                [xsi].pTargetName, xsi, xbx
    .else
      OCall [xsi].pCertValidator::TLS_CertValidator.ValidateEx, pCertContext, NULL, xsi, xbx
    .endif
  .else
    ; --- Server side: validate the client certificate ---
    OCall [xsi].pCertValidator::TLS_CertValidator.ValidateClientEx, pCertContext, xsi, xbx
  .endif
  .if eax != 0
    mov [xsi].dLastError, eax
  .else
    mov dResult, OBJ_OK
  .endif

@@Exit:
  .if pCertContext != NULL
    invoke CertFreeCertificateContext, pCertContext
  .endif
  mov eax, dResult
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.ProcessHandshakeData
; Purpose:    Processes incoming handshake data. Branches based on bIsClient flag:
;             - Client (bIsClient=TRUE): Uses InitializeSecurityContext continuation calls.
;             - Server (bIsClient=FALSE): Uses AcceptSecurityContext.
;             Handles SEC_I_CONTINUE_NEEDED, SEC_E_OK, SEC_I_INCOMPLETE_CREDENTIALS,
;             SEC_E_INCOMPLETE_MESSAGE, SECBUFFER_EXTRA, and error conditions.
;             On completion: peer validation (fail closed), stream sizes, buffers, state DATA.
;             OnHandshakeComplete is only fired for the first handshake, not for
;             renegotiations or TLS 1.3 post-handshake messages.
; Arguments:  Arg1: -> Handshake data received from peer.
;             Arg2: Data size in bytes.
;             Arg3: -> NetComConnection (for sending reply tokens and callbacks).
; Return:     eax = OBJ_OK on success, error code on failure.

Method TLS_SChannelContext.ProcessHandshakeData, uses xbx xdi xsi, pData:POINTER, dDataSize:DWORD, pConnection:POINTER
  local InBuffers[2]:SecBuffer
  local InBufferDesc:SecBufferDesc
  local OutBuffer:SecBuffer
  local OutBufferDesc:SecBufferDesc
  local dwSSPIOutFlags:DWORD
  local dContextReq:DWORD
  local tsExpiry:TimeStamp
  local dStatus:DWORD
  local pCertContext:POINTER
  local SchannelCred:SCHANNEL_CRED
  local pSNIHostname:POINTER
  local dSNILen:DWORD
  local bClientCertTried:DWORD
  local ConnInfo:SecPkgContext_ConnectionInfo
  local dFailCode:DWORD
  local cSNIHostname[TLS_MAX_SNI_LENGTH + 1]:BYTE

  SetObject xsi

  ; Store connection pointer
  m2m [xsi].pConnection, pConnection, xax
  mov bClientCertTried, FALSE

  ; TLS 1.2 renegotiation: ISC/ASC get only the handshake records in front of the first
  ; application data record (they would discard it silently); KeepExtra keeps the rest, the
  ; receive path ends the connection with TLS_RENEGOTIATION_DATA_LOST.
  OCall xsi.ClassifyHandshakeData, pData, dDataSize
  mov dDataSize, edx

  ; Branch: Client vs Server
  .if [xsi].bIsClient == FALSE
    jmp @@ServerPath
  .endif

  ; ===========================================================================
  ; CLIENT PATH: InitializeSecurityContext continuation
  ; ===========================================================================
@@RetryISC:
  ; --- Build input SecBufferDesc ---
  mov InBufferDesc.ulVersion, SECBUFFER_VERSION
  mov InBufferDesc.cBuffers, 2
  lea xax, InBuffers
  mov InBufferDesc.pBuffers, xax

  ; InBuffer[0]: SECBUFFER_TOKEN with handshake data (already in reassembly buffer)
  m2m InBuffers[0 * sizeof SecBuffer].cbBuffer, dDataSize, eax
  mov InBuffers[0 * sizeof SecBuffer].BufferType, SECBUFFER_TOKEN
  m2m InBuffers[0 * sizeof SecBuffer].pvBuffer, pData, xax

  ; InBuffer[1]: SECBUFFER_EMPTY (for SECBUFFER_EXTRA detection)
  mov InBuffers[1 * sizeof SecBuffer].cbBuffer, 0
  mov InBuffers[1 * sizeof SecBuffer].BufferType, SECBUFFER_EMPTY
  mov InBuffers[1 * sizeof SecBuffer].pvBuffer, NULL

  ; --- Build output SecBufferDesc (SSPI allocates memory) ---
  mov OutBufferDesc.ulVersion, SECBUFFER_VERSION
  mov OutBufferDesc.cBuffers, 1
  lea xax, OutBuffer
  mov OutBufferDesc.pBuffers, xax
  mov OutBuffer.cbBuffer, 0
  mov OutBuffer.BufferType, SECBUFFER_TOKEN
  mov OutBuffer.pvBuffer, NULL

  ; --- Call InitializeSecurityContextA (continuation - pass existing context) ---
  ; ANSI variant: pTargetName is always stored as ANSI (also in WIDE builds).
  lea xbx, [xsi].hCredential
  lea xdi, [xsi].hSecurityContext
  invoke InitializeSecurityContextA, \
         xbx, \                               ; phCredential
         xdi, \                               ; phContext (existing context for continuation)
         [xsi].pTargetName, \                 ; pszTargetName (hostname for SNI)
         TLS_CLIENT_ISC_FLAGS or ISC_REQ_ALLOCATE_MEMORY, \ ; fContextReq
         0, \                                 ; Reserved1
         0, \                                 ; TargetDataRep
         addr InBufferDesc, \                 ; pInput
         0, \                                 ; Reserved2
         NULL, \                              ; phNewContext (NULL for continuation)
         addr OutBufferDesc, \                ; pOutput
         addr dwSSPIOutFlags, \               ; pfContextAttr
         addr tsExpiry                        ; ptsExpiry
  mov dStatus, eax

  .if dStatus == SEC_I_CONTINUE_NEEDED
    ; --- Send output token, keep unconsumed data, wait for more ---
    OCall xsi.SendToken, addr OutBuffer
    lea xbx, InBuffers
    add xbx, sizeof SecBuffer
    OCall xsi.KeepExtra, xbx, pData, dDataSize
    mov eax, OBJ_OK
    jmp @@Exit

  .elseif dStatus == SEC_E_OK
    ; --- Handshake complete ---
    OCall xsi.SendToken, addr OutBuffer
    lea xbx, InBuffers
    add xbx, sizeof SecBuffer
    OCall xsi.KeepExtra, xbx, pData, dDataSize        ;BEFORE AllocateBuffers (no use-after-free)
    jmp @@HandshakeComplete

  .elseif dStatus == SEC_I_INCOMPLETE_CREDENTIALS
    ; --- Server requests a client certificate ---
    OCall xsi.FreeToken, addr OutBuffer

    ; Only one attempt - avoid an endless loop if SChannel asks again
    .if bClientCertTried != FALSE
      mov [xsi].dLastError, TLS_CLIENT_CERT_NOT_PROVIDED
      .if [xsi].pClientCertProvider == NULL
        mov [xsi].dLastError, TLS_CLIENT_CERT_REQUIRED
      .endif
      jmp @@HandshakeFailed
    .endif
    mov bClientCertTried, TRUE

    ; No certificate: repeat ISC with the current credentials. SChannel sends an empty
    ; certificate list, the server goes on (optional request) or ends the handshake with an
    ; alert (certificate required).
    .if [xsi].pClientCertProvider == NULL
      jmp @@RetryISC
    .endif
    ; Cipher suite restriction that could not be copied: fail closed (no SChannel defaults)
    .if [xsi].pAllowedCipherSuites == NULL && [xsi].dCipherSuiteCount != 0
      mov [xsi].dLastError, TLS_BUFFER_ALLOC_FAILED
      jmp @@HandshakeFailed
    .endif
    OCall [xsi].pClientCertProvider::TLS_ClientCertProvider.GetClientCert
    .if xax == NULL
      jmp @@RetryISC
    .endif
    mov pCertContext, xax

    ; Recreate credentials with the client certificate (AcquireCredentials releases the current
    ; ones: an own handle is freed, a cache entry released)
    invoke MemZero, addr SchannelCred, sizeof SCHANNEL_CRED
    mov SchannelCred.dwVersion, SCHANNEL_CRED_VERSION
    mov SchannelCred.cCreds, 1
    lea xax, pCertContext
    mov SchannelCred.paCred, xax
    mov SchannelCred.dwFlags, SCH_CRED_NO_DEFAULT_CREDS or SCH_USE_STRONG_CRYPTO
    mov SchannelCred.dwSessionLifespan, 1
    m2m SchannelCred.grBitEnabledProtocols, [xsi].dAllowedProtocols, eax
    m2m SchannelCred.palgSupportedAlgs, [xsi].pAllowedCipherSuites, xax
    m2m SchannelCred.cSupportedAlgs, [xsi].dCipherSuiteCount, eax

    OCall xsi.AcquireCredentials, SECPKG_CRED_OUTBOUND, addr SchannelCred, pCertContext
    mov dStatus, eax

    ; SChannel holds its own reference to the certificate
    invoke CertFreeCertificateContext, pCertContext

    .if dStatus != SEC_E_OK
      m2m [xsi].dLastError, dStatus, eax
      jmp @@HandshakeFailed
    .endif

    ; Retry InitializeSecurityContext with the same input data
    jmp @@RetryISC

  .elseif dStatus == SEC_E_INCOMPLETE_MESSAGE
    ; --- Need more data from server ---
    ; dReassemblyUsed stays unchanged - caller will append more data on next call.
    OCall xsi.FreeToken, addr OutBuffer
    OCall xsi.CheckIncompleteRecord, pData, dDataSize
    .if eax != OBJ_OK
      mov [xsi].dLastError, eax
      jmp @@HandshakeFailed
    .endif
    mov eax, OBJ_OK
    jmp @@Exit

  .else
    ; --- Any other status: Handshake failed ---
    ; Covers protocol version rejection and cipher suite mismatch (SEC_E_ALGORITHM_MISMATCH).
    ; With ISC_REQ_EXTENDED_ERROR the output token may contain an alert for the peer.
    OCall xsi.SendToken, addr OutBuffer
    m2m [xsi].dLastError, dStatus, eax
    jmp @@HandshakeFailed
  .endif


  ; ===========================================================================
  ; SERVER PATH: AcceptSecurityContext
  ; ===========================================================================
@@ServerPath:

  ; --- SNI Extraction and Credential Initialization (first call only) ---
  .if [xsi].bCredentialValid == FALSE
    ; SslGetServerIdentity needs the complete ClientHello record. Large ClientHellos (e.g. with
    ; post-quantum key shares) often span several TCP segments => wait for the whole record,
    ; otherwise the SNI is lost and the credentials are created for the wrong certificate.
    ; dReassemblyUsed stays unchanged, ProcessReceived appends more data and calls again.
    .if dDataSize < 5
      mov eax, OBJ_OK
      jmp @@Exit
    .endif
    mov xax, pData
    .if BYTE ptr [xax] == 16h                           ;TLS handshake record
      movzx ecx, BYTE ptr [xax + 3]                     ;Record length (big endian)
      shl ecx, 8
      mov cl, BYTE ptr [xax + 4]
      add ecx, 5                                        ;+ record header
      .if ecx > dDataSize
        ; Oversized record: ASC does not reject it, it waits for the rest (stall)
        OCall xsi.CheckIncompleteRecord, pData, dDataSize
        .if eax != OBJ_OK
          mov [xsi].dLastError, eax
          jmp @@HandshakeFailed
        .endif
        mov eax, OBJ_OK
        jmp @@Exit
      .endif
    .endif

    ; Extract SNI hostname from ClientHello using SslGetServerIdentity
    mov pSNIHostname, NULL
    mov dSNILen, 0
    invoke SslGetServerIdentity, pData, dDataSize, addr pSNIHostname, addr dSNILen, 0
    ; SEC_E_OK = SNI found, pSNIHostname points INTO pData buffer (no alloc needed)
    ; Any other status = no SNI, pSNIHostname stays NULL
    .if eax != 0
      mov pSNIHostname, NULL
    .endif
    ; The provider gets a checked lowercase copy with a terminating zero, or NULL if the name is
    ; invalid (contract of TLS_ServerCertProvider.GetServerCert)
    .if pSNIHostname != NULL
      OCall xsi.CopySNIHostname, pSNIHostname, dSNILen, addr cSNIHostname
      mov dSNILen, eax
      .if eax == 0
        DbgWarning "TLS: Invalid SNI host name ignored"
        mov pSNIHostname, NULL
      .else
        lea xax, cSNIHostname
        mov pSNIHostname, xax
      .endif
    .else
      mov dSNILen, 0
    .endif

    ; Initialize server credentials with SNI info for certificate selection
    OCall xsi.InitCredentials, SECPKG_CRED_INBOUND, pSNIHostname, dSNILen
    .if eax != OBJ_OK
      mov [xsi].dLastError, eax
      jmp @@HandshakeFailed
    .endif
  .endif

  ; --- Build input SecBufferDesc for AcceptSecurityContext ---
  mov InBufferDesc.ulVersion, SECBUFFER_VERSION
  mov InBufferDesc.cBuffers, 2
  lea xax, InBuffers
  mov InBufferDesc.pBuffers, xax

  m2m InBuffers[0 * sizeof SecBuffer].cbBuffer, dDataSize, eax
  mov InBuffers[0 * sizeof SecBuffer].BufferType, SECBUFFER_TOKEN
  m2m InBuffers[0 * sizeof SecBuffer].pvBuffer, pData, xax

  mov InBuffers[1 * sizeof SecBuffer].cbBuffer, 0
  mov InBuffers[1 * sizeof SecBuffer].BufferType, SECBUFFER_EMPTY
  mov InBuffers[1 * sizeof SecBuffer].pvBuffer, NULL

  ; --- Build output SecBufferDesc (SSPI allocates memory, ASC_REQ_ALLOCATE_MEMORY) ---
  mov OutBufferDesc.ulVersion, SECBUFFER_VERSION
  mov OutBufferDesc.cBuffers, 1
  lea xax, OutBuffer
  mov OutBufferDesc.pBuffers, xax
  mov OutBuffer.cbBuffer, 0
  mov OutBuffer.BufferType, SECBUFFER_TOKEN
  mov OutBuffer.pvBuffer, NULL

  ; --- Server context flags: request a client certificate only with mutual auth ---
  mov eax, TLS_SERVER_ASC_FLAGS
  .if [xsi].bMutualAuth != FALSE
    or eax, ASC_REQ_MUTUAL_AUTH
  .endif
  mov dContextReq, eax

  ; --- Call AcceptSecurityContext ---
  lea xbx, [xsi].hCredential
  lea xdi, [xsi].hSecurityContext
  .if [xsi].bContextValid == FALSE
    ; First call: phContext = NULL, phNewContext = &hSecurityContext
    invoke AcceptSecurityContext, \
           xbx, \                               ; phCredential
           NULL, \                              ; phContext (NULL for first call)
           addr InBufferDesc, \                 ; pInput
           dContextReq, \                       ; fContextReq
           0, \                                 ; TargetDataRep (not used with stream)
           xdi, \                               ; phNewContext
           addr OutBufferDesc, \                ; pOutput
           addr dwSSPIOutFlags, \               ; pfContextAttr
           addr tsExpiry                        ; ptsExpiry
  .else
    ; Continuation call: phContext = &hSecurityContext
    invoke AcceptSecurityContext, \
           xbx, \                               ; phCredential
           xdi, \                               ; phContext (existing context)
           addr InBufferDesc, \                 ; pInput
           dContextReq, \                       ; fContextReq
           0, \                                 ; TargetDataRep
           NULL, \                              ; phNewContext (NULL for continuation)
           addr OutBufferDesc, \                ; pOutput
           addr dwSSPIOutFlags, \               ; pfContextAttr
           addr tsExpiry                        ; ptsExpiry
  .endif
  mov dStatus, eax

  .if dStatus == SEC_I_CONTINUE_NEEDED
    mov [xsi].bContextValid, TRUE
    OCall xsi.SendToken, addr OutBuffer
    lea xbx, InBuffers
    add xbx, sizeof SecBuffer
    OCall xsi.KeepExtra, xbx, pData, dDataSize
    mov eax, OBJ_OK
    jmp @@Exit

  .elseif dStatus == SEC_E_OK
    mov [xsi].bContextValid, TRUE
    OCall xsi.SendToken, addr OutBuffer
    lea xbx, InBuffers
    add xbx, sizeof SecBuffer
    OCall xsi.KeepExtra, xbx, pData, dDataSize        ;BEFORE AllocateBuffers (no use-after-free)
    jmp @@HandshakeComplete

  .elseif dStatus == SEC_E_INCOMPLETE_MESSAGE
    OCall xsi.FreeToken, addr OutBuffer
    OCall xsi.CheckIncompleteRecord, pData, dDataSize
    .if eax != OBJ_OK
      mov [xsi].dLastError, eax
      jmp @@HandshakeFailed
    .endif
    mov eax, OBJ_OK
    jmp @@Exit

  .else
    ; Covers protocol version rejection and cipher suite mismatch (SEC_E_ALGORITHM_MISMATCH).
    ; ASC returns no alert token when it rejects the ClientHello: no token of this handshake
    ; was sent yet, so the alert goes out in clear.
    .if (OutBuffer.pvBuffer == NULL || OutBuffer.cbBuffer == 0) && [xsi].bContextValid == FALSE
      OCall xsi.SendRejectAlert, pData, dDataSize
    .endif
    OCall xsi.SendToken, addr OutBuffer               ;Alert for the peer, if any
    m2m [xsi].dLastError, dStatus, eax
    jmp @@HandshakeFailed
  .endif


  ; ===========================================================================
  ; Handshake complete (client and server)
  ; ===========================================================================
@@HandshakeComplete:
  ; (a) Validate the peer certificate BEFORE the session becomes usable (fail closed)
  OCall xsi.ValidatePeer
  .if eax != OBJ_OK
    OCall xsi.SendValidationAlert                       ;Tell the peer why it ends (fatal alert)
    mov dFailCode, TLS_CERTIFICATE_INVALID
    jmp @@Fail
  .endif

  ; (b) QueryContextAttributes(SECPKG_ATTR_STREAM_SIZES) -> StreamSizes
  lea xbx, [xsi].hSecurityContext
  lea xdi, [xsi].StreamSizes
  invoke QueryContextAttributesA, xbx, SECPKG_ATTR_STREAM_SIZES, xdi
  .if eax != SEC_E_OK
    mov [xsi].dLastError, eax
    jmp @@HandshakeFailed
  .endif

  ; (b2) Negotiated protocol (GetNegotiatedProtocol, ClassifyHandshakeData)
  lea xbx, [xsi].hSecurityContext
  invoke QueryContextAttributesA, xbx, SECPKG_ATTR_CONNECTION_INFO, addr ConnInfo
  .if eax == SEC_E_OK
    m2m [xsi].dNegotiatedProtocol, ConnInfo.dwProtocol, eax
  .endif

  ; (c) Buffers based on StreamSizes (content of the reassembly buffer is preserved)
  OCall xsi.AllocateBuffers
  .if eax != OBJ_OK
    mov [xsi].dLastError, eax
    jmp @@HandshakeFailed
  .endif

  ; (d) Session established
  mov [xsi].dState, TLS_STATE_DATA

  ; (e) Notify the protocol - only for the initial handshake
  .if [xsi].bHandshakeDone == FALSE
    mov [xsi].bHandshakeDone, TRUE
    mov xbx, pConnection
    mov xbx, [xbx].$Obj(NetComConnection).pProtocol
    OCall xbx::NetComProtocol.OnHandshakeComplete, pConnection
  .endif
  mov eax, OBJ_OK
  jmp @@Exit


  ; ===========================================================================
  ; Handshake failed (client and server)
  ; ===========================================================================
@@HandshakeFailed:
  mov dFailCode, TLS_HANDSHAKE_FAILED
@@Fail:
  ; The original SECURITY_STATUS / HRESULT is preserved in dLastError (see TranslateError).
  mov [xsi].dState, TLS_STATE_ERROR
  mov xbx, pConnection
  mov xbx, [xbx].$Obj(NetComConnection).pProtocol
  OCall xbx::NetComProtocol.OnHandshakeFailed, pConnection, [xsi].dLastError
  mov xbx, pConnection
  mov xbx, [xbx].$Obj(NetComConnection).pProtocol
  OCall xbx::NetComProtocol.OnError, pConnection, NULL, dFailCode
  ; Close connection
  OCall pConnection::NetComConnection.Disconnect, SD_BOTH
  mov eax, dFailCode

@@Exit:
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.StartClientHandshake
; Purpose:    Initiates a TLS client handshake.
;             Sets state to TLS_STATE_HANDSHAKE, initializes client credentials (anonymous),
;             calls InitializeSecurityContext (first call, no input buffer) to generate the
;             initial handshake token, and sends it via NetComConnection.QueueSendRaw.
; Arguments:  Arg1: -> NetComConnection.
; Return:     eax = OBJ_OK on success, error code on failure.

Method TLS_SChannelContext.StartClientHandshake, uses xbx xdi xsi, pConnection:POINTER
  local OutBuffer:SecBuffer
  local OutBufferDesc:SecBufferDesc
  local dwSSPIOutFlags:DWORD
  local tsExpiry:TimeStamp

  SetObject xsi

  ; Set client mode flag
  mov [xsi].bIsClient, TRUE
  mov [xsi].bHandshakeDone, FALSE
  mov [xsi].bCloseNotifyReceived, FALSE

  ; Store connection pointer for later use in ProcessHandshakeData
  m2m [xsi].pConnection, pConnection, xax

  ; Transition state: NONE -> HANDSHAKE
  mov [xsi].dState, TLS_STATE_HANDSHAKE

  ; Initialize client credentials (SECPKG_CRED_OUTBOUND, anonymous - no cert)
  OCall xsi.InitCredentials, SECPKG_CRED_OUTBOUND, NULL, 0
  .if eax != OBJ_OK
    mov [xsi].dState, TLS_STATE_ERROR
    jmp @@Exit
  .endif

  ; Allocate reassembly buffer early for handshake data accumulation.
  ; It must hold at least one complete TLS record (header + 16K + expansion).
  .if [xsi].pReassemblyBuffer == NULL
    MemAlloc TLS_MAX_RECORD_SIZE, MEM_INIT_ZERO
    .if xax == NULL
      mov [xsi].dState, TLS_STATE_ERROR
      mov eax, TLS_BUFFER_ALLOC_FAILED
      jmp @@Exit
    .endif
    mov [xsi].pReassemblyBuffer, xax
    mov [xsi].dReassemblyCapacity, TLS_MAX_RECORD_SIZE
    mov [xsi].dReassemblyUsed, 0
  .endif

  ; Prepare output SecBufferDesc for InitializeSecurityContext
  mov OutBufferDesc.ulVersion, SECBUFFER_VERSION
  mov OutBufferDesc.cBuffers, 1
  lea xax, OutBuffer
  mov OutBufferDesc.pBuffers, xax
  mov OutBuffer.cbBuffer, 0
  mov OutBuffer.BufferType, SECBUFFER_TOKEN
  mov OutBuffer.pvBuffer, NULL

  ; Call InitializeSecurityContextA (first call - pContext=NULL, pInput=NULL)
  lea xbx, [xsi].hCredential
  lea xdi, [xsi].hSecurityContext
  invoke InitializeSecurityContextA, \
         xbx, \                               ; phCredential
         NULL, \                              ; phContext (NULL for first call)
         [xsi].pTargetName, \                 ; pszTargetName (ANSI hostname for SNI, or NULL)
         TLS_CLIENT_ISC_FLAGS or ISC_REQ_ALLOCATE_MEMORY, \ ; fContextReq
         0, \                                 ; Reserved1
         0, \                                 ; TargetDataRep (not used with stream)
         NULL, \                              ; pInput (NULL for first call)
         0, \                                 ; Reserved2
         xdi, \                               ; phNewContext
         addr OutBufferDesc, \                ; pOutput
         addr dwSSPIOutFlags, \               ; pfContextAttr
         addr tsExpiry                        ; ptsExpiry

  .if eax == SEC_I_CONTINUE_NEEDED || eax == SEC_E_OK
    ; Context handle is now valid
    mov [xsi].bContextValid, TRUE
    OCall xsi.SendToken, addr OutBuffer               ;ClientHello
    mov eax, OBJ_OK
  .else
    ; InitializeSecurityContext failed on first call
    mov [xsi].dLastError, eax
    mov [xsi].dState, TLS_STATE_ERROR
    OCall xsi.FreeToken, addr OutBuffer
    mov eax, TLS_HANDSHAKE_FAILED
  .endif

@@Exit:
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.StartServerHandshake
; Purpose:    Initiates a TLS server handshake.
;             Sets bIsClient=FALSE, transitions state to TLS_STATE_HANDSHAKE,
;             initializes server credentials (SECPKG_CRED_INBOUND) using the configured
;             TLS_ServerCertProvider. Unlike client, the server does NOT generate an initial
;             token - it waits for the client's ClientHello.
; Arguments:  Arg1: -> NetComConnection.
; Return:     eax = OBJ_OK on success, error code on failure.
; Notes:      The server certificate is obtained during InitCredentials via the
;             TLS_ServerCertProvider. A valid certificate with a private key is required.

Method TLS_SChannelContext.StartServerHandshake, uses xbx xsi, pConnection:POINTER
  SetObject xsi

  ; Set server mode flag
  mov [xsi].bIsClient, FALSE
  mov [xsi].bHandshakeDone, FALSE
  mov [xsi].bCloseNotifyReceived, FALSE

  ; Store connection pointer for later use in ProcessHandshakeData
  m2m [xsi].pConnection, pConnection, xax

  ; Transition state: NONE -> HANDSHAKE
  mov [xsi].dState, TLS_STATE_HANDSHAKE

  ; Initialize server credentials: DEFERRED to ProcessHandshakeData (SNI support).
  ; Credentials will be created after extracting SNI from the ClientHello,
  ; allowing GetServerCert to receive the hostname for multi-vhost selection.

  ; Allocate reassembly buffer early for handshake data accumulation.
  ; It must hold at least one complete TLS record (header + 16K + expansion).
  .if [xsi].pReassemblyBuffer == NULL
    MemAlloc TLS_MAX_RECORD_SIZE, MEM_INIT_ZERO
    .if xax == NULL
      mov [xsi].dState, TLS_STATE_ERROR
      mov eax, TLS_BUFFER_ALLOC_FAILED
      jmp @@Exit
    .endif
    mov [xsi].pReassemblyBuffer, xax
    mov [xsi].dReassemblyCapacity, TLS_MAX_RECORD_SIZE
    mov [xsi].dReassemblyUsed, 0
  .endif

  ; Server is now in HANDSHAKE state, waiting for client's ClientHello
  ; No initial token is sent - the server waits passively
  mov eax, OBJ_OK

@@Exit:
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.Shutdown
; Purpose:    Initiates TLS shutdown sequence.
;             Applies the SCHANNEL_SHUTDOWN control token to the security context, then calls
;             InitializeSecurityContext (client) or AcceptSecurityContext (server) to generate
;             the shutdown token. The token is sent to the peer via QueueSendRaw, and the state
;             transitions to TLS_STATE_SHUTDOWN.
;             Also answers the peer's close_notify (the state is TLS_STATE_SHUTDOWN already).
; Arguments:  Arg1: -> NetComConnection.
; Return:     eax = OBJ_OK if the close_notify token was queued, otherwise TLS_SHUTDOWN_FAILED
;             (dLastError holds a failed SSPI status; the state is TLS_STATE_ERROR then).

Method TLS_SChannelContext.Shutdown, uses xsi, pConnection:POINTER
  local dStatus:DWORD
  local ShutdownToken:DWORD
  local OutBuffer:SecBuffer

  SetObject xsi

  ; Guard: Without a security context there is nothing to shut down
  .if [xsi].bContextValid == FALSE
    mov [xsi].dState, TLS_STATE_SHUTDOWN
    mov eax, OBJ_OK
    jmp @@Exit
  .endif

  ; SCHANNEL_SHUTDOWN is needed in every state, also after the peer's close_notify
  ; (TLS_STATE_SHUTDOWN, set by Decrypt on SEC_I_CONTEXT_EXPIRED): without it ISC/ASC start a
  ; renegotiation (server: HelloRequest) instead of generating the close_notify.
  ; Apply the shutdown token and let ISC/ASC generate the close_notify
  mov ShutdownToken, SCHANNEL_SHUTDOWN
  OCall xsi.GenerateControlToken, addr ShutdownToken, sizeof DWORD, addr OutBuffer
  mov dStatus, eax

  ; No more application data from now on
  mov [xsi].dState, TLS_STATE_SHUTDOWN
  m2m [xsi].pConnection, pConnection, xax
  .if SDWORD ptr dStatus < 0 || OutBuffer.pvBuffer == NULL || OutBuffer.cbBuffer == 0
    ; No close_notify token: the context cannot be shut down cleanly
    .if SDWORD ptr dStatus < 0
      m2m [xsi].dLastError, dStatus, eax
    .endif
    OCall xsi.FreeToken, addr OutBuffer
    mov [xsi].dState, TLS_STATE_ERROR
    mov eax, TLS_SHUTDOWN_FAILED
    jmp @@Exit
  .endif

  ; Send the close_notify token (unencrypted, it is already protected by SChannel) and free it
  OCall xsi.SendToken, addr OutBuffer
  .if eax == FALSE
    mov [xsi].dState, TLS_STATE_ERROR
    mov eax, TLS_SHUTDOWN_FAILED
    jmp @@Exit
  .endif

  mov eax, OBJ_OK

@@Exit:
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.GenerateControlToken
; Purpose:    Applies a control token to the security context and lets InitializeSecurityContext
;             (client) or AcceptSecurityContext (server) generate the resulting message:
;             SCHANNEL_SHUTDOWN -> close_notify, SCHANNEL_ALERT_TOKEN -> alert record.
; Arguments:  Arg1: -> Control token.
;             Arg2: Control token size in BYTEs.
;             Arg3: -> SecBuffer that receives the output token (SSPI allocated). The caller
;                   sends it (SendToken) or frees it (FreeToken); it is always initialized.
; Return:     eax = SECURITY_STATUS of ApplyControlToken or ISC/ASC.

Method TLS_SChannelContext.GenerateControlToken, uses xbx xdi xsi, pToken:POINTER, \
                                              dTokenSize:DWORD, pOutBuffer:POINTER
  local InBuffer:SecBuffer
  local BufferDesc:SecBufferDesc
  local tsExpiry:TimeStamp
  local dOutAttrs:DWORD

  SetObject xsi
  mov xdi, pOutBuffer
  mov [xdi].SecBuffer.cbBuffer, 0
  mov [xdi].SecBuffer.BufferType, SECBUFFER_TOKEN
  mov [xdi].SecBuffer.pvBuffer, NULL

  ; Apply the control token
  m2m InBuffer.cbBuffer, dTokenSize, eax
  mov InBuffer.BufferType, SECBUFFER_TOKEN
  m2m InBuffer.pvBuffer, pToken, xax
  mov BufferDesc.ulVersion, SECBUFFER_VERSION
  mov BufferDesc.cBuffers, 1
  lea xax, InBuffer
  mov BufferDesc.pBuffers, xax
  lea xbx, [xsi].hSecurityContext
  invoke ApplyControlToken, xbx, addr BufferDesc
  .if eax != SEC_E_OK
    jmp @@Exit
  .endif

  ; Generate the message (no input)
  mov BufferDesc.pBuffers, xdi
  lea xbx, [xsi].hSecurityContext
  lea xdi, [xsi].hCredential
  .if [xsi].bIsClient != FALSE
    invoke InitializeSecurityContextA, \
           xdi, \                     ; phCredential
           xbx, \                     ; phContext (existing)
           NULL, \                    ; pszTargetName
           ISC_REQ_SEQUENCE_DETECT or ISC_REQ_REPLAY_DETECT or ISC_REQ_CONFIDENTIALITY or ISC_REQ_ALLOCATE_MEMORY or ISC_REQ_STREAM, \
           0, \                       ; Reserved1
           0, \                       ; TargetDataRep
           NULL, \                    ; pInput
           0, \                       ; Reserved2
           xbx, \                     ; phNewContext (same)
           addr BufferDesc, \         ; pOutput
           addr dOutAttrs, \          ; pfContextAttr
           addr tsExpiry              ; ptsExpiry
  .else
    invoke AcceptSecurityContext, \
           xdi, \                     ; phCredential
           xbx, \                     ; phContext (existing)
           NULL, \                    ; pInput
           ASC_REQ_SEQUENCE_DETECT or ASC_REQ_REPLAY_DETECT or ASC_REQ_CONFIDENTIALITY or ASC_REQ_ALLOCATE_MEMORY or ASC_REQ_STREAM, \
           0, \                       ; TargetDataRep
           xbx, \                     ; phNewContext (same)
           addr BufferDesc, \         ; pOutput
           addr dOutAttrs, \          ; pfContextAttr
           addr tsExpiry              ; ptsExpiry
  .endif

@@Exit:
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.SendValidationAlert
; Purpose:    Sends a fatal alert after ValidatePeer rejected the peer certificate, so the peer
;             learns why the connection ends instead of seeing a bare FIN. The alert number
;             follows dLastError: no certificate -> handshake_failure (40), expired (45),
;             revoked (44), untrusted root / chain -> unknown_ca (48), wrong usage ->
;             unsupported_certificate (43), E_ACCESSDENIED (own validator) -> access_denied
;             (49), anything else (e.g. CERT_E_CN_NO_MATCH) -> bad_certificate (42).
; Arguments:  None.
; Return:     Nothing. Errors are ignored, the connection is closed anyway.

Method TLS_SChannelContext.SendValidationAlert, uses xsi
  local AlertToken:SCHANNEL_ALERT_TOKEN
  local OutBuffer:SecBuffer

  SetObject xsi
  mov eax, [xsi].dLastError
  mov ecx, TLS1_ALERT_BAD_CERTIFICATE
  .if eax == SEC_E_NO_CREDENTIALS || eax == SEC_E_CERT_UNKNOWN
    mov ecx, TLS1_ALERT_HANDSHAKE_FAILURE
  .elseif eax == CERT_E_EXPIRED
    mov ecx, TLS1_ALERT_CERTIFICATE_EXPIRED
  .elseif eax == CERT_E_REVOKED
    mov ecx, TLS1_ALERT_CERTIFICATE_REVOKED
  .elseif eax == CERT_E_UNTRUSTEDROOT || eax == CERT_E_CHAINING || eax == CERT_E_UNTRUSTEDTESTROOT
    mov ecx, TLS1_ALERT_UNKNOWN_CA
  .elseif eax == CERT_E_WRONG_USAGE
    mov ecx, TLS1_ALERT_UNSUPPORTED_CERT
  .elseif eax == E_ACCESSDENIED
    mov ecx, TLS1_ALERT_ACCESS_DENIED
  .endif
  mov AlertToken.dwAlertNumber, ecx
  mov AlertToken.dwTokenType, SCHANNEL_ALERT
  mov AlertToken.dwAlertType, TLS1_ALERT_FATAL

  OCall xsi.GenerateControlToken, addr AlertToken, sizeof SCHANNEL_ALERT_TOKEN, addr OutBuffer
  .if SDWORD ptr eax >= 0
    OCall xsi.SendToken, addr OutBuffer
  .else
    OCall xsi.FreeToken, addr OutBuffer
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.SendRejectAlert
; Purpose:    Sends a fatal alert in clear when AcceptSecurityContext rejected the ClientHello
;             without an output token (SChannel returns none, e.g. for SEC_E_ALGORITHM_MISMATCH),
;             so the peer learns why the connection ends. The alert is protocol_version (70) if
;             the client's version (ClientHello.legacy_version) is below every allowed protocol
;             up to TLS 1.2, otherwise handshake_failure (40). The record carries the client's
;             version, at most TLS 1.2 (0303h).
; Arguments:  Arg1: -> Received data, starting with the ClientHello record.
;             Arg2: Size of the received data in BYTEs.
; Return:     Nothing. Errors are ignored, the connection is closed anyway.
; Note:       Only before any token of the handshake was sent: there are no keys yet.

Method TLS_SChannelContext.SendRejectAlert, uses xsi, pData:POINTER, dDataSize:DWORD
  local bRecord[8]:BYTE

  SetObject xsi
  ; Client version: record header (5 BYTEs), handshake header (4 BYTEs), legacy_version
  mov ecx, 0301h                                        ;Unknown: TLS 1.0
  .if dDataSize >= 11
    mov xdx, pData
    .if BYTE ptr [xdx] == TLS_RECORD_HANDSHAKE && \
        BYTE ptr [xdx + 5] == TLS_HANDSHAKE_CLIENT_HELLO
      movzx ecx, BYTE ptr [xdx + 9]
      shl ecx, 8
      mov cl, BYTE ptr [xdx + 10]
    .endif
  .endif

  ; Lowest allowed version up to TLS 1.2 (0 = TLS 1.3 only or SChannel defaults: not known)
  mov eax, [xsi].dAllowedProtocols
  xor edx, edx
  .if eax & (SP_PROT_SSL3_CLIENT or SP_PROT_SSL3_SERVER)
    mov edx, 0300h
  .elseif eax & (SP_PROT_TLS1_0_CLIENT or SP_PROT_TLS1_0_SERVER)
    mov edx, 0301h
  .elseif eax & (SP_PROT_TLS1_1_CLIENT or SP_PROT_TLS1_1_SERVER)
    mov edx, 0302h
  .elseif eax & (SP_PROT_TLS1_2_CLIENT or SP_PROT_TLS1_2_SERVER)
    mov edx, 0303h
  .endif
  mov eax, TLS1_ALERT_HANDSHAKE_FAILURE
  .if edx != 0 && ecx < edx
    mov eax, TLS1_ALERT_PROTOCOL_VERSION
  .endif
  .if ecx > 0303h
    mov ecx, 0303h
  .endif

  mov bRecord[0], TLS_RECORD_ALERT
  mov edx, ecx
  shr edx, 8
  mov bRecord[1], dl                                    ;Record version
  mov bRecord[2], cl
  mov bRecord[3], 0                                     ;Length = 2
  mov bRecord[4], 2
  mov bRecord[5], TLS1_ALERT_FATAL
  mov bRecord[6], al                                    ;Alert number
  .if [xsi].pConnection != NULL
    OCall [xsi].pConnection::NetComConnection.QueueSendRaw, addr bRecord, 7
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.GetNegotiatedProtocol
; Purpose:    Returns the protocol of the last completed handshake.
; Arguments:  None.
; Return:     eax = SP_PROT_xxx flag (SecPkgContext_ConnectionInfo.dwProtocol) or 0.

Method TLS_SChannelContext.GetNegotiatedProtocol, uses xsi
  SetObject xsi
  mov eax, [xsi].dNegotiatedProtocol
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.CopySNIHostname
; Purpose:    Check the SNI host name of a ClientHello and copy it in lowercase with a terminating
;             zero (contract of TLS_ServerCertProvider.GetServerCert). Valid: 1..TLS_MAX_SNI_LENGTH
;             characters, labels of 1..63 characters from letters, digits, '-' and '_', separated
;             by single dots, no trailing dot (RFC 6066).
; Arguments:  Arg1: -> Host name from SslGetServerIdentity (not zero-terminated).
;             Arg2: Length in bytes.
;             Arg3: -> Destination buffer of at least TLS_MAX_SNI_LENGTH + 1 bytes.
; Return:     eax = Length of the copy without the zero, 0 if the name is invalid (the destination
;             then holds an empty string).

Method TLS_SChannelContext.CopySNIHostname, uses xbx xdi xsi, pSource:POINTER, dLength:DWORD, pDest:POINTER
  mov xsi, pSource
  mov xdi, pDest
  mov ecx, dLength
  .if ecx == 0 || ecx > TLS_MAX_SNI_LENGTH
    jmp @@Invalid
  .endif
  xor ebx, ebx                                        ;ebx = index
  xor edx, edx                                        ;edx = length of the current label
  .repeat
    mov al, [xsi + xbx]
    .if al == '.'
      .if edx == 0
        jmp @@Invalid                                 ;Leading dot or empty label
      .endif
      xor edx, edx
    .else
      .if al >= 'A' && al <= 'Z'
        or al, 20h                                    ;Lowercase
      .elseif al >= 'a' && al <= 'z'
      .elseif al >= '0' && al <= '9'
      .elseif al == '-' || al == '_'
      .else
        jmp @@Invalid
      .endif
      inc edx
      .if edx > 63
        jmp @@Invalid
      .endif
    .endif
    mov [xdi + xbx], al
    inc ebx
  .until ebx == ecx
  .if edx == 0
    jmp @@Invalid                                     ;Trailing dot
  .endif
  mov BYTE ptr [xdi + xbx], 0
  mov eax, ebx
  ExitMethod

@@Invalid:
  mov BYTE ptr [xdi], 0
  xor eax, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.InitCredentials
; Purpose:    Initializes SSPI credentials (AcquireCredentials: shared handle of the credential
;             cache or an own AcquireCredentialsHandle).
;             In client mode (SECPKG_CRED_OUTBOUND): Creates anonymous credentials without a
;             certificate. In server mode (SECPKG_CRED_INBOUND): Obtains the server certificate
;             from the configured TLS_ServerCertProvider and uses it for credential creation.
; Arguments:  Arg1: dUsage - SECPKG_CRED_OUTBOUND (client) or SECPKG_CRED_INBOUND (server).
;             Arg2: -> SNI host name for GetServerCert (checked copy, see CopySNIHostname) or NULL.
;             Arg3: SNI host name length without the terminating zero.
; Return:     eax = OBJ_OK on success, TLS_SERVER_CERT_REQUIRED / TLS_SERVER_CERT_NOT_PROVIDED /
;             TLS_CREDENTIAL_ERROR / TLS_BUFFER_ALLOC_FAILED on failure.

Method TLS_SChannelContext.InitCredentials, uses xbx xsi, dUsage:DWORD, pSNIHostname:POINTER, dSNILen:DWORD
  local SchannelCred:SCHANNEL_CRED
  local pCertContext:POINTER
  local dACHStatus:DWORD

  SetObject xsi

  ; Cipher suite restriction that could not be copied: fail closed (no SChannel defaults)
  .if [xsi].pAllowedCipherSuites == NULL && [xsi].dCipherSuiteCount != 0
    mov eax, TLS_BUFFER_ALLOC_FAILED
    mov [xsi].dLastError, eax
    jmp @@Exit
  .endif

  ; Zero-initialize SCHANNEL_CRED structure
  lea xbx, SchannelCred
  xor eax, eax
  mov ecx, sizeof SCHANNEL_CRED
@@ZeroLoop:
  mov BYTE ptr [xbx + xcx - 1], 0
  dec ecx
  jnz @@ZeroLoop

  ; Set version
  mov SchannelCred.dwVersion, SCHANNEL_CRED_VERSION

  ; Initialize certificate pointer
  mov pCertContext, NULL

  ; Branch: Server mode vs Client mode
  .if dUsage == SECPKG_CRED_INBOUND
    ; --- Server mode: Obtain certificate from TLS_ServerCertProvider ---

    ; Check that a ServerCertProvider is set
    .if [xsi].pServerCertProvider == NULL
      mov eax, TLS_SERVER_CERT_REQUIRED
      jmp @@Exit
    .endif

    ; Call GetServerCert on the provider (pass SNI hostname for multi-vhost selection)
    OCall [xsi].pServerCertProvider::TLS_ServerCertProvider.GetServerCert, pSNIHostname, dSNILen
    .if xax == NULL
      mov eax, TLS_SERVER_CERT_NOT_PROVIDED
      jmp @@Exit
    .endif

    ; Store the certificate context pointer
    mov pCertContext, xax

    ; Set up SCHANNEL_CRED for server with 1 certificate
    mov SchannelCred.cCreds, 1
    lea xax, pCertContext
    mov SchannelCred.paCred, xax

    ; Server flags: strong crypto, no mapping of client certificates to Windows accounts
    ; (mutual authentication is decided by the certificate validator only)
    mov SchannelCred.dwFlags, SCH_USE_STRONG_CRYPTO or SCH_CRED_NO_SYSTEM_MAPPER

  .else
    ; --- Client mode: Anonymous credentials (no certificate) ---
    mov SchannelCred.cCreds, 0
    mov SchannelCred.paCred, NULL

    ; Client flags: no default creds + strong crypto + disable session cache
    mov SchannelCred.dwFlags, SCH_CRED_NO_DEFAULT_CREDS or SCH_USE_STRONG_CRYPTO
    mov SchannelCred.dwSessionLifespan, 1     ;Minimal lifespan - effectively disables session cache

  .endif

  ; Set protocol versions from TLS_Context configuration (Req 8.8)
  ; SChannel will reject connections from peers using protocol versions not in this bitmask.
  ; E.g., if only SP_PROT_TLS1_2 | SP_PROT_TLS1_3 is set, TLS 1.0/1.1 peers are rejected.
  m2m SchannelCred.grBitEnabledProtocols, [xsi].dAllowedProtocols, eax

  ; Set cipher suites from TLS_Context configuration (Req 8.9)
  ; SChannel will return SEC_E_ALGORITHM_MISMATCH if no common cipher suite exists.
  ; (may be NULL/0 = use SChannel defaults)
  m2m SchannelCred.palgSupportedAlgs, [xsi].pAllowedCipherSuites, xax
  m2m SchannelCred.cSupportedAlgs, [xsi].dCipherSuiteCount, eax

  ; Acquire the credentials: shared handle of the credential cache or an own handle
  OCall xsi.AcquireCredentials, dUsage, addr SchannelCred, pCertContext
  mov dACHStatus, eax

  ; SChannel holds its own reference to the server certificate => release ours
  .if pCertContext != NULL
    invoke CertFreeCertificateContext, pCertContext
  .endif

  ; Check result (SECURITY_STATUS, SEC_E_OK = 0); AcquireCredentials set bCredentialValid
  mov eax, dACHStatus
  .if eax == 0
    mov eax, OBJ_OK
  .else
    mov [xsi].dLastError, eax
;   DbgWarning "TLS: InitCredentials failed"
    mov eax, TLS_CREDENTIAL_ERROR
  .endif

@@Exit:
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.AcquireCredentials
; Purpose:    Releases the current credentials and acquires new ones: with a credential cache
;             (pCredCache, from the config) the shared handle of its entry, otherwise an own
;             handle (AcquireSChannelHandle).
; Arguments:  Arg1: dUsage - SECPKG_CRED_INBOUND (server) or SECPKG_CRED_OUTBOUND (client).
;             Arg2: -> SCHANNEL_CRED.
;             Arg3: -> CERT_CONTEXT in paCred of the SCHANNEL_CRED or NULL.
; Return:     eax = SECURITY_STATUS; with SEC_E_OK hCredential and bCredentialValid are set.
; Note:       The caller keeps its reference to the certificate context and frees it.

Method TLS_SChannelContext.AcquireCredentials, uses xbx xsi, dUsage:DWORD, pSchannelCred:POINTER, \
                                                pCertContext:POINTER
  local pEntry:POINTER

  SetObject xsi
  OCall xsi.ReleaseCredentials

  .if [xsi].pCredCache != NULL
    ; Shared handle: the context keeps a copy of the handle and the entry for Release
    OCall [xsi].pCredCache::TLS_SChannelCredCache.Acquire, dUsage, pSchannelCred, \
                                                          pCertContext, addr pEntry
    .if eax == SEC_E_OK
      mov xbx, pEntry
      mov [xsi].pCredEntry, xbx
      mov xcx, [xbx].TLS_CRED_ENTRY.hCredential.dwLower
      mov [xsi].hCredential.dwLower, xcx
      mov xcx, [xbx].TLS_CRED_ENTRY.hCredential.dwUpper
      mov [xsi].hCredential.dwUpper, xcx
      mov [xsi].bCredentialValid, TRUE
    .endif
  .else
    ; Own handle
    lea xbx, [xsi].hCredential
    invoke AcquireSChannelHandle, dUsage, pSchannelCred, xbx
    .if eax == SEC_E_OK
      mov [xsi].bCredentialValid, TRUE
    .endif
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.ReleaseCredentials
; Purpose:    Releases the credentials of the context: a cache entry is released (the cache frees
;             the shared handle), an own handle is freed.
; Arguments:  None.
; Return:     Nothing.

Method TLS_SChannelContext.ReleaseCredentials, uses xbx xsi
  SetObject xsi
  .if [xsi].pCredEntry != NULL
    OCall [xsi].pCredCache::TLS_SChannelCredCache.Release, [xsi].pCredEntry
    mov [xsi].pCredEntry, NULL
  .elseif [xsi].bCredentialValid != FALSE
    lea xbx, [xsi].hCredential
    invoke FreeCredentialsHandle, xbx
  .endif
  mov [xsi].bCredentialValid, FALSE
  xor eax, eax
  mov [xsi].hCredential.dwLower, xax
  mov [xsi].hCredential.dwUpper, xax
MethodEnd

; ==================================================================================================
;    TranslateError - Static error string data
; ==================================================================================================

CStr szTLS_ErrWrongPrincipal,  "Server name does not match the certificate"
CStr szTLS_ErrUntrustedRoot,   "Certificate not trusted"
CStr szTLS_ErrCertExpired,     "Certificate expired"
CStr szTLS_ErrAlgoMismatch,    "No common protocol version or cipher suite"
CStr szTLS_ErrInsufficientMem, "Insufficient memory for the SSPI operation"
CStr szTLS_ErrUnknown,         "Unknown SSPI error"

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelContext.TranslateError
; Purpose:    Translates a SECURITY_STATUS code into a human-readable English error string.
;             Maps well-known SChannel error codes to specific messages. For unknown codes,
;             returns a generic "Unknown SSPI error" string.
; Arguments:  Arg1: dStatus - The SECURITY_STATUS value to translate.
; Return:     xax -> Static zero-terminated CHR string (ANSI or WIDE, like the build).
; Notes:      The returned pointer is valid indefinitely (points to .const data).
;             The caller does NOT free the returned string.

Method TLS_SChannelContext.TranslateError, uses xsi, dStatus:DWORD
  SetObject xsi

  mov eax, dStatus
  .if eax == SEC_E_WRONG_PRINCIPAL
    lea xax, szTLS_ErrWrongPrincipal
  .elseif eax == SEC_E_UNTRUSTED_ROOT
    lea xax, szTLS_ErrUntrustedRoot
  .elseif eax == SEC_E_CERT_EXPIRED
    lea xax, szTLS_ErrCertExpired
  .elseif eax == SEC_E_ALGORITHM_MISMATCH
    lea xax, szTLS_ErrAlgoMismatch
  .elseif eax == SEC_E_INSUFFICIENT_MEMORY
    lea xax, szTLS_ErrInsufficientMem
  .else
    lea xax, szTLS_ErrUnknown
  .endif
MethodEnd

endif
