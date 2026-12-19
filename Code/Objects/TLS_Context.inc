; ==================================================================================================
; Title:      TLS_Context.inc
; Author:     Kai Liebenau
; Version:    C.2.8
; Purpose:    ObjAsm TLS/SSL encryption support for the NetCom framework.
;             Defines TLS state constants, search type constants, error codes, and the abstract
;             TLS_Context base class used by NetComConnection for polymorphic TLS operations.
; Links:      - https://learn.microsoft.com/en-us/windows/win32/secauthn/schannel
;             - https://learn.microsoft.com/en-us/windows/win32/secauthn/creating-an-schannel-security-context
; Notes:      Applications that use TLS load this object before NetCom (MakeObjects or LoadObjects);
;             NetCom itself includes only its definition, so NetCom without TLS links no TLS code.
;             Version C.2.8
;               - New abstract methods SendData (fragment, encrypt and send application data) and
;                 ProcessReceived (TLS record state machine of the receive path). They replace
;                 NetComConnection.QueueSendTLS and the state machine of
;                 NetComConnection.OnReceivedTLS; NetCom calls only these two in the data path.
;               - The reassembly buffer fields (pReassemblyBuffer, dReassemblyCapacity,
;                 dReassemblyUsed, pDeferredExtra) and dMaxMessageSize moved to
;                 TLS_SChannelContext: NetCom no longer accesses them, every engine keeps its own
;                 buffers.
;             Version C.2.7
;               - SetAllowedCipherSuites copies the array (before: the caller's pointer was kept).
;                 If the copy cannot be allocated, it returns TLS_BUFFER_ALLOC_FAILED and keeps
;                 the restriction as "not available", so the next credential acquisition fails
;                 instead of running without the restriction.
;               - New Done: frees the cipher suite array and the target name.
;               - New error code TLS_RECORD_OVERFLOW: a TLS record that does not fit into the
;                 reassembly buffer ends the connection at once (before: stall until a timeout).
;             Version C.2.6
;               - New virtual method ClassifyHandshakeData: detects application data records that
;                 arrive during a TLS 1.2 renegotiation (SChannel cannot deliver them); new error
;                 code TLS_RENEGOTIATION_DATA_LOST.
;             Version C.2.5
;               - New abstract method ApplyConfig: transfers a TLS_Connection_Config to the
;                 context (replaces NetComConnection.ApplyTLSConfig, NetCom no longer needs the
;                 TLS_Connection_Config definition).
;             Version C.2.4
;               - Error messages translated to English.
;             Version C.2.3
;               - bCloseNotifyReceived (set by Decrypt on the peer's close_notify, TLS half-close),
;                 new error code TLS_SHUTDOWN_FAILED.
;             Version C.2.2
;               - New error code TLS_TRUNCATED (peer FIN without close_notify).
;             Version C.2.1
;               - bHandshakeDone moved here from TLS_SChannelContext (NetComSupervisor handshake
;                 timeout), new error code TLS_HANDSHAKE_TIMEOUT.
;             Version C.1.0
;               - Initial release.
; ==================================================================================================


; ==================================================================================================
;    TLS State Constants
; ==================================================================================================

TLS_STATE_NONE              equ   0         ;No TLS activity
TLS_STATE_HANDSHAKE         equ   1         ;TLS handshake in progress
TLS_STATE_DATA              equ   2         ;TLS session established, data transfer active
TLS_STATE_SHUTDOWN          equ   3         ;TLS shutdown in progress
TLS_STATE_ERROR             equ   4         ;TLS error state, connection must be closed


; ==================================================================================================
;    Handshake Data Actions (TLS_Context.ClassifyHandshakeData)
; ==================================================================================================

TLS_HSDATA_HANDSHAKE        equ   0         ;Pass the data to ProcessHandshakeData
TLS_HSDATA_APPDATA          equ   1         ;Application data record first (renegotiation)

TLS_RECORD_APPLICATION_DATA equ   23        ;TLS record content type application_data


; ==================================================================================================
;    TLS Certificate Search Type Constants
; ==================================================================================================

TLS_SEARCH_BY_SUBJECT       equ   1         ;Search certificate by subject name
TLS_SEARCH_BY_SERIAL        equ   2         ;Search certificate by serial number
TLS_SEARCH_BY_THUMBPRINT    equ   3         ;Search certificate by thumbprint (SHA-1 hash)


; ==================================================================================================
;    TLS Error Codes
; ==================================================================================================

ERROR_BASE = 111111130
AddErrMsg TLS_CREDENTIAL_ERROR,           "TLS credential initialization failed"
AddErrMsg TLS_HANDSHAKE_FAILED,           "TLS handshake failed"
AddErrMsg TLS_ENCRYPT_ERROR,              "TLS encryption failed"
AddErrMsg TLS_DECRYPT_ERROR,              "TLS decryption failed"
AddErrMsg TLS_CERTIFICATE_INVALID,        "TLS certificate invalid"
AddErrMsg TLS_CLIENT_CERT_REQUIRED,       "Client certificate requested by the server, no provider set"
AddErrMsg TLS_CLIENT_CERT_NOT_PROVIDED,   "Client certificate provider returned no certificate"
AddErrMsg TLS_SERVER_CERT_REQUIRED,       "Server certificate provider not set"
AddErrMsg TLS_SERVER_CERT_NOT_PROVIDED,   "Server certificate provider returned no certificate"
AddErrMsg TLS_SERVER_CERT_NO_PRIVATE_KEY, "Server certificate without private key"
AddErrMsg TLS_BUFFER_ALLOC_FAILED,        "TLS buffer allocation failed"
AddErrMsg TLS_CONFIG_DURING_HANDSHAKE,    "TLS configuration change not allowed during an active handshake"
AddErrMsg TLS_HANDSHAKE_TIMEOUT,          "TLS handshake timeout"
AddErrMsg TLS_TRUNCATED,                  "TLS connection ended by the peer without close_notify"
AddErrMsg TLS_SHUTDOWN_FAILED,            "TLS shutdown failed, no close_notify sent"
AddErrMsg TLS_RENEGOTIATION_DATA_LOST,    "TLS application data received during a renegotiation, it cannot be delivered"
AddErrMsg TLS_RECORD_OVERFLOW,            "TLS record larger than the receive buffer, it can never be complete"


; ==================================================================================================
;    SChannel Protocol Version Constants (Windows SDK)
; ==================================================================================================

ifndef SP_PROT_TLS1_2_CLIENT
  SP_PROT_TLS1_2_CLIENT     equ   00000800h
endif
ifndef SP_PROT_TLS1_2_SERVER
  SP_PROT_TLS1_2_SERVER     equ   00000400h
endif
ifndef SP_PROT_TLS1_2
  SP_PROT_TLS1_2            equ   SP_PROT_TLS1_2_CLIENT or SP_PROT_TLS1_2_SERVER
endif
ifndef SP_PROT_TLS1_3_CLIENT
  SP_PROT_TLS1_3_CLIENT     equ   00002000h
endif
ifndef SP_PROT_TLS1_3_SERVER
  SP_PROT_TLS1_3_SERVER     equ   00001000h
endif
ifndef SP_PROT_TLS1_3
  SP_PROT_TLS1_3            equ   SP_PROT_TLS1_3_CLIENT or SP_PROT_TLS1_3_SERVER
endif


; ==================================================================================================
;    TLS_Context Object Definition
; ==================================================================================================

; --------------------------------------------------------------------------------------------------
; Object:     TLS_Context
; Purpose:    Abstract base class for TLS operations per connection.
;             Defines the interface through which NetComConnection polymorphically performs
;             TLS operations. Derived classes (e.g. TLS_SChannelContext) implement the
;             concrete behavior.
; Notes:      Virtual abstract methods must be overridden by derived classes.
;             NetComConnection uses StartClientHandshake / StartServerHandshake, SendData,
;             ProcessReceived, Shutdown, GetState and ApplyConfig. Encrypt, Decrypt and
;             ProcessHandshakeData are the primitives of an engine, called by its own SendData /
;             ProcessReceived.
;             Configuration methods (SetAllowedProtocols, SetAllowedCipherSuites) enforce
;             protection: they return an error if called while a handshake is active.

ifdef ??NetComTlsDefsOnly                               ;Set by NetCom.inc (definitions only)
  @Err <TLS_Context Error: load TLS_Context before NetCom>
endif

Object TLS_Context, TLS_ContextID, Primer
  RedefineMethod    Done

  ; --- Abstract methods (must be implemented by derived classes) ---
  VirtualAbstract   Encrypt,              POINTER, DWORD, POINTER, POINTER
                                          ; pPlaintext, dPlaintextSize, ppEncrypted, pdEncryptedSize
  VirtualAbstract   Decrypt,              POINTER, DWORD, POINTER, POINTER
                                          ; pCiphertext, dCiphertextSize, ppPlaintext, pdPlaintextSize
  VirtualAbstract   ProcessHandshakeData, POINTER, DWORD, POINTER
                                          ; pData, dDataSize, pConnection
  VirtualAbstract   StartClientHandshake, POINTER
                                          ; pConnection
  VirtualAbstract   StartServerHandshake, POINTER
                                          ; pConnection
  VirtualAbstract   Shutdown,             POINTER
                                          ; pConnection
  VirtualAbstract   GetState              ; Return in eax: TLS_STATE_xxx
  VirtualAbstract   ApplyConfig,          POINTER
                                          ; pTLS_Connection_Config (NULL = keep the settings)
  VirtualAbstract   SendData,             POINTER, POINTER, DWORD
                                          ; pConnection, pData, dDataSize
                                          ; -> eax = plaintext BYTEs queued
  VirtualAbstract   ProcessReceived,      POINTER
                                          ; pConnection (connection CritSect held)

  ; --- Concrete virtual methods (configuration & query) ---
  VirtualMethod     SetCertValidator,       POINTER       ; pTLS_CertValidator
  VirtualMethod     SetClientCertProvider,  POINTER       ; pTLS_ClientCertProvider
  VirtualMethod     SetServerCertProvider,  POINTER       ; pTLS_ServerCertProvider
  VirtualMethod     SetAllowedProtocols,    DWORD         ; dProtocolBitmask
  VirtualMethod     SetAllowedCipherSuites, POINTER, DWORD  ; pAlgIDArray, dCount
  VirtualMethod     SetTargetName,          POINTER       ; pszTargetName (ANSI, for SNI + cert validation)
  VirtualMethod     SetVerifyServerName,    DWORD         ; TRUE/FALSE
  VirtualMethod     SetMutualAuth,          DWORD         ; TRUE/FALSE (server: request + require client cert)
  VirtualMethod     GetNegotiatedProtocol                 ; Return in eax
  VirtualMethod     GetNegotiatedCipherSuite              ; Return in eax
  VirtualMethod     ClassifyHandshakeData,  POINTER, DWORD  ; pData, dDataSize
                                                          ; -> eax = TLS_HSDATA_xxx, edx = BYTEs

  ; --- Instance variables ---
  DefineVariable    pCertValidator,       POINTER,  NULL
  DefineVariable    pClientCertProvider,  POINTER,  NULL
  DefineVariable    pServerCertProvider,  POINTER,  NULL
  DefineVariable    dAllowedProtocols,    DWORD,    SP_PROT_TLS1_2 or SP_PROT_TLS1_3
  DefineVariable    pAllowedCipherSuites, POINTER,  NULL  ;Owned copy of the ALG_ID array
  DefineVariable    dCipherSuiteCount,    DWORD,    0     ;!= 0 with pAllowedCipherSuites = NULL:
                                                          ;restriction not available (fail closed)
  DefineVariable    pTargetName,          POINTER,  NULL  ;Server hostname for SNI (ANSI, owned via StrNewA)
  DefineVariable    bVerifyServerName,    DWORD,    TRUE  ;Validate cert CN/SAN against pTargetName
  DefineVariable    bMutualAuth,          DWORD,    FALSE ;Server: request and require a client certificate
  DefineVariable    bHandshakeDone,       DWORD,    FALSE ;TRUE after the first completed handshake
  DefineVariable    bCloseNotifyReceived, DWORD,    FALSE ;TRUE after the peer's close_notify
ObjectEnd


; ==================================================================================================

if IMPLEMENT

; ==================================================================================================
;    TLS_Context implementation
; ==================================================================================================

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Context.Done
; Purpose:    Frees the memory owned by the base class (cipher suite array, target name).
;             Derived classes call it last (ACall xsi.Done).
; Arguments:  None.
; Return:     Nothing.

Method TLS_Context.Done, uses xsi
  SetObject xsi
  .if [xsi].pAllowedCipherSuites != NULL
    MemFree [xsi].pAllowedCipherSuites
    mov [xsi].pAllowedCipherSuites, NULL
  .endif
  mov [xsi].dCipherSuiteCount, 0
  .if [xsi].pTargetName != NULL
    invoke StrDispose, [xsi].pTargetName
    mov [xsi].pTargetName, NULL
  .endif
  ACall xsi.Done
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Context.SetCertValidator
; Purpose:    Sets the certificate validator instance used for peer certificate validation.
; Arguments:  Arg1: -> TLS_CertValidator instance (or NULL to clear).
; Return:     Nothing.

Method TLS_Context.SetCertValidator, uses xsi, pValidator:POINTER
  SetObject xsi
  m2m [xsi].pCertValidator, pValidator, xax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Context.SetClientCertProvider
; Purpose:    Sets the client certificate provider instance used for mutual authentication.
; Arguments:  Arg1: -> TLS_ClientCertProvider instance (or NULL to clear).
; Return:     Nothing.

Method TLS_Context.SetClientCertProvider, uses xsi, pProvider:POINTER
  SetObject xsi
  m2m [xsi].pClientCertProvider, pProvider, xax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Context.SetServerCertProvider
; Purpose:    Sets the server certificate provider instance used for server-side TLS.
; Arguments:  Arg1: -> TLS_ServerCertProvider instance (or NULL to clear).
; Return:     Nothing.

Method TLS_Context.SetServerCertProvider, uses xsi, pProvider:POINTER
  SetObject xsi
  m2m [xsi].pServerCertProvider, pProvider, xax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Context.SetAllowedProtocols
; Purpose:    Sets the allowed TLS protocol version bitmask.
;             Returns an error if called while a handshake is in progress.
; Arguments:  Arg1: Protocol bitmask (combination of SP_PROT_TLS1_x constants).
; Return:     eax = OBJ_OK on success, TLS_CONFIG_DURING_HANDSHAKE if handshake active.

Method TLS_Context.SetAllowedProtocols, uses xsi, dProtocolMask:DWORD
  SetObject xsi
  ; Check configuration protection: reject if handshake is active
  OCall xsi.GetState
  .if eax == TLS_STATE_HANDSHAKE
    mov eax, TLS_CONFIG_DURING_HANDSHAKE
  .else
    m2m [xsi].dAllowedProtocols, dProtocolMask, eax
    mov eax, OBJ_OK
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Context.SetAllowedCipherSuites
; Purpose:    Sets the allowed cipher suite algorithm ID array. The array is COPIED, the caller's
;             memory is not needed afterwards. dCount = 0 removes the restriction (SChannel
;             defaults).
;             Fail closed: if the copy cannot be allocated, or pAlgIDs is NULL with dCount != 0
;             (TLS_Connection_Config.SetCipherSuites after a failed allocation), the context
;             keeps dCount without an array. The next credential acquisition then fails with
;             TLS_BUFFER_ALLOC_FAILED instead of using all cipher suites.
;             Returns an error if called while a handshake is in progress.
; Arguments:  Arg1: -> ALG_ID array.
;             Arg2: Number of elements in the array.
; Return:     eax = OBJ_OK on success, TLS_CONFIG_DURING_HANDSHAKE if handshake active,
;                   TLS_BUFFER_ALLOC_FAILED if the restriction is not available.

Method TLS_Context.SetAllowedCipherSuites, uses xbx xdi xsi, pAlgIDs:POINTER, dCount:DWORD
  SetObject xsi
  ; Check configuration protection: reject if handshake is active
  OCall xsi.GetState
  .if eax == TLS_STATE_HANDSHAKE
    mov eax, TLS_CONFIG_DURING_HANDSHAKE
    ExitMethod
  .endif

  ; Copy the new array first (pAlgIDs may point to the current one)
  xor ebx, ebx                                          ;xbx -> copy, NULL = none
  .if pAlgIDs != NULL && dCount != 0
    mov edi, dCount
    shl edi, 2                                          ;* sizeof ALG_ID
    MemAlloc edi
    mov xbx, xax
    .if xax != NULL
      invoke MemClone, xbx, pAlgIDs, edi
    .endif
  .endif

  ; Replace the current array
  .if [xsi].pAllowedCipherSuites != NULL
    MemFree [xsi].pAllowedCipherSuites
  .endif
  mov [xsi].pAllowedCipherSuites, xbx
  m2m [xsi].dCipherSuiteCount, dCount, eax
  mov eax, OBJ_OK
  .if xbx == NULL && dCount != 0
    mov eax, TLS_BUFFER_ALLOC_FAILED
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Context.GetNegotiatedProtocol
; Purpose:    Returns the negotiated TLS protocol version after a successful handshake.
; Arguments:  None.
; Return:     eax = Negotiated protocol version (0 if no handshake completed).
; Note:       Derived classes should set a member variable with the negotiated value and
;             override this method. Base implementation returns 0.

Method TLS_Context.GetNegotiatedProtocol
  xor eax, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Context.ClassifyHandshakeData
; Purpose:    Classifies buffered data in TLS_STATE_HANDSHAKE.
;             During a TLS 1.2 renegotiation the peer may still send application data with the
;             old keys until its ChangeCipherSpec. SChannel cannot deliver it: ISC/ASC discard
;             such a record silently, and DecryptMessage returns SEC_E_CONTEXT_EXPIRED from the
;             SEC_I_RENEGOTIATE on. ProcessHandshakeData therefore passes only the records in
;             front of the first application data record to ISC/ASC, and the receive path ends
;             the connection with TLS_RENEGOTIATION_DATA_LOST instead of losing data silently.
;             The content type is byte 0 of the record header, readable also for encrypted
;             records. Not used for the first handshake and for TLS 1.3, where every encrypted
;             record has the outer type application_data.
; Arguments:  Arg1: -> Buffered data (starts with a record header).
;             Arg2: Data size in BYTEs.
; Return:     eax = TLS_HSDATA_HANDSHAKE: pass the data to ProcessHandshakeData.
;                   TLS_HSDATA_APPDATA:   an application data record comes first.
;             edx = BYTEs for ISC/ASC: the records in front of the first application data record,
;                   or all data.

Method TLS_Context.ClassifyHandshakeData, uses xbx xsi, pData:POINTER, dDataSize:DWORD
  local dAction:DWORD, dRun:DWORD

  SetObject xsi
  mov dAction, TLS_HSDATA_HANDSHAKE
  m2m dRun, dDataSize, eax
  .if [xsi].bHandshakeDone != FALSE                     ;Renegotiation, not the first handshake
    OCall xsi.GetNegotiatedProtocol
    .if eax != 0
      .ifBitClr eax, SP_PROT_TLS1_3
        mov xbx, pData
        xor ecx, ecx                                    ;ecx = offset of the current record
        .while ecx < dDataSize
          mov eax, dDataSize
          sub eax, ecx
          .break .if eax < 5                            ;Incomplete record header
          movzx edx, BYTE ptr [xbx + xcx + 3]           ;Record length (big endian)
          shl edx, 8
          mov dl, BYTE ptr [xbx + xcx + 4]
          add edx, 5                                    ;+ record header
          .if BYTE ptr [xbx + xcx] == TLS_RECORD_APPLICATION_DATA
            mov dRun, ecx
            .if ecx == 0
              mov dAction, TLS_HSDATA_APPDATA
            .endif
            .break
          .endif
          add ecx, edx
        .endw
      .endif
    .endif
  .endif
  mov eax, dAction
  mov edx, dRun
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Context.GetNegotiatedCipherSuite
; Purpose:    Returns the negotiated cipher suite after a successful handshake.
; Arguments:  None.
; Return:     eax = Negotiated cipher suite ALG_ID (0 if no handshake completed).
; Note:       Derived classes should set a member variable with the negotiated value and
;             override this method. Base implementation returns 0.

Method TLS_Context.GetNegotiatedCipherSuite
  xor eax, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Context.SetTargetName
; Purpose:    Sets the target server hostname for SNI (Server Name Indication) and
;             certificate validation. The string is COPIED into owned memory (StrNewA).
;             Previous value is freed via StrDispose.
; Arguments:  Arg1: -> ANSI hostname string (or NULL to disable SNI).
; Return:     Nothing.

Method TLS_Context.SetTargetName, uses xsi, pszName:POINTER
  SetObject xsi
  ; Free previous
  DbgStrA pszName
  .if [xsi].pTargetName != NULL
    invoke StrDispose, [xsi].pTargetName
    mov [xsi].pTargetName, NULL
  .endif
  ; Copy new
  .if pszName != NULL
    invoke StrNewA, pszName
    mov [xsi].pTargetName, xax
    DbgStrA [xsi].pTargetName
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Context.SetVerifyServerName
; Purpose:    Sets whether to verify server certificate CN/SAN against the target hostname.
; Arguments:  Arg1: TRUE to verify, FALSE to skip hostname verification.
; Return:     Nothing.

Method TLS_Context.SetVerifyServerName, uses xsi, bVerify:DWORD
  SetObject xsi
  m2m [xsi].bVerifyServerName, bVerify, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Context.SetMutualAuth
; Purpose:    Server side: request a client certificate during the handshake and require it.
;             The client certificate is validated with TLS_CertValidator.ValidateClientEx. The
;             default validator accepts every trusted client certificate with the client
;             authentication EKU; restricting the clients is the job of an own validator.
; Arguments:  Arg1: TRUE to require a client certificate, FALSE otherwise.
; Return:     eax = OBJ_OK on success, TLS_CONFIG_DURING_HANDSHAKE if handshake active.

Method TLS_Context.SetMutualAuth, uses xsi, bMutual:DWORD
  SetObject xsi
  OCall xsi.GetState
  .if eax == TLS_STATE_HANDSHAKE
    mov eax, TLS_CONFIG_DURING_HANDSHAKE
  .else
    m2m [xsi].bMutualAuth, bMutual, eax
    mov eax, OBJ_OK
  .endif
MethodEnd

endif
