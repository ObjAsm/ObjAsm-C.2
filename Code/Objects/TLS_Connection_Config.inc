; ==================================================================================================
; Title:      TLS_Connection_Config.inc
; Author:     Kai Liebenau
; Version:    C.2.4
; Purpose:    TLS configuration container for NetCom connections.
;             Bundles all TLS settings needed by a connection for the handshake phase.
;             Read-Only from the connection's perspective. Can be shared across multiple
;             connections (e.g. same server config for all accepted connections) and changed
;             while they are created: every setter takes the lock exclusively, the reader
;             (TLS_Context.ApplyConfig) takes it shared while it copies the settings.
; Notes:      - pTargetName and pCipherSuites are OWNED (heap-copied, freed in Done). There is no
;               getter for them: a pointer handed out could be freed by a setter of another
;               thread. Readers access them only between LockRead and UnlockRead.
;             - pCertValidator, pClientCertProvider, pServerCertProvider are NOT owned
;               (references to external objects/templates managed by the application). An
;               object replaced by a setter must live until no connection uses it any more.
;             - NetCom does not use this object: NetComConnection passes the pointer returned by
;               NetComProtocol.OnConfigureTLS to TLS_Context.ApplyConfig. Load it after
;               TLS_Context and before TLS_SChannelContext (MakeObjects or LoadObjects).
;             - Needs SRWLOCK (synchapi.inc, Windows Vista or later).
;             - pCredentialCache is OWNED: the TLS engine creates it on first use (see
;               TLS_SChannelContext.ApplyConfig), Done destroys it. The config outlives every
;               connection, so does its cache. Lock order: config lock -> cache lock.
;             Version C.2.4, December 2026
;               - Credential cache (O20 part 2): bCredentialCache (default TRUE, SetCredentialCache,
;                 GetCredentialCache) and the owned pCredentialCache, an engine object derived
;                 from the new abstract TLS_CredentialCache. SetAllowedProtocols, SetCipherSuites,
;                 SetClientCertProvider, SetServerCertProvider and SetCredentialCache flush it.
;             Version C.2.3
;               - Thread safe: SRWLOCK, setters exclusive, LockRead/UnlockRead (shared) for
;                 readers. A setter of another thread freed the target name or the cipher suite
;                 array while ApplyConfig copied it (use after free).
;               - GetTargetName and GetCipherSuites removed: they returned pointers into memory
;                 that a setter may free. ApplyConfig reads the fields under LockRead.
;               - SetTargetName copies the new name before it frees the old one.
;               - bValidatorIsSet removed (set, never read).
;             Version C.2.2
;               - SetCipherSuites returns TLS_BUFFER_ALLOC_FAILED if the copy cannot be
;                 allocated and keeps the restriction as "not available" (fail closed: the
;                 handshake fails); before, the restriction was dropped silently.
;             Version C.2.1
;               - Own library (TLS_Connection_Config.asm), no longer compiled into NetCom.
;               - Read by TLS_SChannelContext.ApplyConfig (before: NetComConnection.ApplyTLSConfig).
;             Version C.2.0
;               - Initial release.
; ==================================================================================================


ifdef ??NetComTlsDefsOnly                               ;Set by NetCom.inc (definitions only)
  @Err <TLS_Connection_Config Error: load TLS_Context before NetCom>
endif

; --------------------------------------------------------------------------------------------------
; Object:     TLS_CredentialCache
; Purpose:    Abstract base of the credential cache of a TLS engine (SChannel:
;             TLS_SChannelCredCache). A TLS_Connection_Config owns one instance and calls Flush
;             when a value that goes into the credentials changes.
; Notes:      Flush runs under the exclusive lock of the config: it must not call the config.

Object TLS_CredentialCache, TLS_CredentialCacheID, Primer
  VirtualAbstract Flush                                   ; Discard the cached credentials
ObjectEnd


; --------------------------------------------------------------------------------------------------
; Object:     TLS_Connection_Config
; Purpose:    Shareable TLS settings of NetCom connections (see the file header).

Object TLS_Connection_Config, TLS_Connection_ConfigID, Primer
  RedefineMethod  Init,                 POINTER
  RedefineMethod  Done

  ; --- Builder methods (lock exclusively; may be called while connections read the config) ---
  VirtualMethod   SetTargetName,        POINTER           ; pszHostname (ANSI/WIDE, stored as ANSI)
  VirtualMethod   SetAllowedProtocols,  DWORD             ; SP_PROT_TLS1_x bitmask
  VirtualMethod   SetCipherSuites,      POINTER, DWORD    ; pAlgIDArray, dCount (copied!)
  VirtualMethod   SetCertValidator,     POINTER           ; -> TLS_CertValidator instance/template
  VirtualMethod   SetClientCertProvider,POINTER           ; -> TLS_ClientCertProvider
  VirtualMethod   SetServerCertProvider,POINTER           ; -> TLS_ServerCertProvider
  VirtualMethod   SetVerifyServerName,  DWORD             ; TRUE/FALSE
  VirtualMethod   SetMutualAuth,        DWORD             ; TRUE/FALSE (server requests client cert)
  VirtualMethod   SetCredentialCache,   DWORD             ; TRUE (default) / FALSE

  ; --- Readers: shared lock for a consistent state and for the owned fields ---
  StaticMethod    LockRead                                ; Shared lock (setters wait)
  StaticMethod    UnlockRead
  StaticMethod    FlushCredentialCache                    ; Call under the exclusive lock

  ; --- Getter methods (single values, also without LockRead) ---
  VirtualMethod   GetAllowedProtocols                     ; eax = bitmask
  VirtualMethod   GetCertValidator                        ; xax -> TLS_CertValidator or NULL
  VirtualMethod   GetClientCertProvider                   ; xax -> Provider or NULL
  VirtualMethod   GetServerCertProvider                   ; xax -> Provider or NULL
  VirtualMethod   GetVerifyServerName                     ; eax = TRUE/FALSE
  VirtualMethod   GetMutualAuth                           ; eax = TRUE/FALSE
  VirtualMethod   GetCredentialCache                      ; eax = TRUE/FALSE

  ; --- Instance Variables ---
  DefineVariable  pTargetName,          POINTER,  NULL    ; Heap-copied hostname (owned)
  DefineVariable  dAllowedProtocols,    DWORD,    SP_PROT_TLS1_2 or SP_PROT_TLS1_3
  DefineVariable  pCipherSuites,        POINTER,  NULL    ; Heap-copied ALG_ID array (owned)
  DefineVariable  dCipherSuiteCount,    DWORD,    0       ; != 0 without array: not available
  DefineVariable  pCertValidator,       POINTER,  NULL    ; Reference (not owned)
  DefineVariable  pClientCertProvider,  POINTER,  NULL    ; Reference (not owned)
  DefineVariable  pServerCertProvider,  POINTER,  NULL    ; Reference (not owned)
  DefineVariable  bVerifyServerName,    DWORD,    TRUE
  DefineVariable  bMutualAuth,          DWORD,    FALSE
  DefineVariable  bCredentialCache,     DWORD,    TRUE    ; Contexts share credential handles
  DefineVariable  pCredentialCache,     POINTER,  NULL    ; TLS_CredentialCache of the engine (owned)
  DefineVariable  SRWLock,              SRWLOCK,  {}      ; Setters exclusive, readers shared
ObjectEnd


; ==================================================================================================

if IMPLEMENT

; ==================================================================================================
;    TLS_Connection_Config implementation
; ==================================================================================================

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.Init
; Purpose:    Initializes the configuration object with defaults.
; Arguments:  Arg1: -> Owner object.
; Return:     eax = OBJ_OK.

Method TLS_Connection_Config.Init, uses xsi, pOwner:POINTER
  SetObject xsi
  ACall xsi.Init, pOwner
  invoke InitializeSRWLock, addr [xsi].SRWLock
  mov [xsi].pTargetName, NULL
  mov [xsi].dAllowedProtocols, SP_PROT_TLS1_2 or SP_PROT_TLS1_3
  mov [xsi].pCipherSuites, NULL
  mov [xsi].dCipherSuiteCount, 0
  mov [xsi].pCertValidator, NULL
  mov [xsi].pClientCertProvider, NULL
  mov [xsi].pServerCertProvider, NULL
  mov [xsi].bVerifyServerName, TRUE
  mov [xsi].bMutualAuth, FALSE
  mov [xsi].bCredentialCache, TRUE
  mov [xsi].pCredentialCache, NULL
  xor eax, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.Done
; Purpose:    Frees owned resources (credential cache, copied hostname and cipher suite array).
; Arguments:  None.
; Return:     Nothing.
; Note:       No lock: no other thread may use the config any more (the SRWLOCK needs no cleanup).

Method TLS_Connection_Config.Done, uses xsi
  SetObject xsi
  Destroy [xsi].pCredentialCache
  mov [xsi].pCredentialCache, NULL
  .if [xsi].pTargetName != NULL
    invoke StrDispose, [xsi].pTargetName
    mov [xsi].pTargetName, NULL
  .endif
  .if [xsi].pCipherSuites != NULL
    MemFree [xsi].pCipherSuites
    mov [xsi].pCipherSuites, NULL
  .endif
  ACall xsi.Done
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.SetTargetName
; Purpose:    Sets the target server hostname for SNI. The string is COPIED into owned memory.
;             Accepts ANSI or WIDE depending on TARGET_STR_TYPE, stores always as ANSI
;             (SChannel requirement). Freed with StrDispose.
; Arguments:  Arg1: -> Hostname string in current TARGET_STR_TYPE (or NULL to clear).
; Return:     Nothing.
; Note:       The copy is made outside the lock, the old name is freed after the swap, when no
;             reader can use it any more.

Method TLS_Connection_Config.SetTargetName, uses xbx xsi, pszHostname:POINTER
  SetObject xsi
  ; Copy the new name (convert to ANSI if WIDE build)
  xor ebx, ebx                                          ;xbx -> copy, NULL = none
  .if pszHostname != NULL
    if TARGET_STR_TYPE eq STR_TYPE_WIDE
      invoke StrW2NewStrA, pszHostname
    else
      invoke StrNewA, pszHostname
    endif
    mov xbx, xax
  .endif
  ; Swap it in, then free the previous one
  invoke AcquireSRWLockExclusive, addr [xsi].SRWLock
  mov xax, [xsi].pTargetName
  mov [xsi].pTargetName, xbx
  mov xbx, xax
  invoke ReleaseSRWLockExclusive, addr [xsi].SRWLock
  .if xbx != NULL
    invoke StrDispose, xbx
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.SetAllowedProtocols
; Purpose:    Sets the allowed TLS protocol version bitmask.
; Arguments:  Arg1: Protocol bitmask (combination of SP_PROT_TLS1_x constants).
; Return:     Nothing.
; Note:       Flushes the credential cache.

Method TLS_Connection_Config.SetAllowedProtocols, uses xsi, dProtocolMask:DWORD
  SetObject xsi
  invoke AcquireSRWLockExclusive, addr [xsi].SRWLock
  m2m [xsi].dAllowedProtocols, dProtocolMask, eax
  OCall xsi.FlushCredentialCache
  invoke ReleaseSRWLockExclusive, addr [xsi].SRWLock
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.SetCipherSuites
; Purpose:    Sets the allowed cipher suite array. The array is COPIED into owned memory.
;             Fail closed: if the copy cannot be allocated, the config keeps dCount without an
;             array; ApplyConfig passes this on and the handshake fails (TLS_BUFFER_ALLOC_FAILED)
;             instead of running without the restriction.
; Arguments:  Arg1: -> ALG_ID array (or NULL to clear).
;             Arg2: Number of elements.
; Return:     eax = OBJ_OK on success, TLS_BUFFER_ALLOC_FAILED if the copy failed.
; Note:       The copy is made outside the lock, the old array is freed after the swap, when no
;             reader can use it any more. Flushes the credential cache.

Method TLS_Connection_Config.SetCipherSuites, uses xbx xdi xsi, pAlgIDs:POINTER, dCount:DWORD
  local pPrevious:POINTER

  SetObject xsi
  ; Copy the new array first
  xor ebx, ebx                                          ;xbx -> copy, NULL = none
  xor edi, edi                                          ;edi = count to store
  .if pAlgIDs != NULL && dCount != 0
    mov edi, dCount
    shl edi, 2                                          ;* sizeof ALG_ID
    MemAlloc edi
    mov xbx, xax
    .if xax != NULL
      invoke MemClone, xbx, pAlgIDs, edi
    .endif
    mov edi, dCount                                     ;Without an array: not available
  .endif

  ; Swap array and count together, then free the previous array
  invoke AcquireSRWLockExclusive, addr [xsi].SRWLock
  m2m pPrevious, [xsi].pCipherSuites, xax
  mov [xsi].pCipherSuites, xbx
  mov [xsi].dCipherSuiteCount, edi
  OCall xsi.FlushCredentialCache
  invoke ReleaseSRWLockExclusive, addr [xsi].SRWLock
  .if pPrevious != NULL
    MemFree pPrevious
  .endif

  mov eax, OBJ_OK
  .if edi != 0 && xbx == NULL
    mov eax, TLS_BUFFER_ALLOC_FAILED
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.SetCertValidator
; Purpose:    Sets the certificate validator reference (not owned).
; Arguments:  Arg1: -> TLS_CertValidator instance/template (or NULL).
; Return:     Nothing.

Method TLS_Connection_Config.SetCertValidator, uses xsi, pValidator:POINTER
  SetObject xsi
  invoke AcquireSRWLockExclusive, addr [xsi].SRWLock
  m2m [xsi].pCertValidator, pValidator, xax
  invoke ReleaseSRWLockExclusive, addr [xsi].SRWLock
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.SetClientCertProvider
; Purpose:    Sets the client certificate provider reference (not owned).
; Arguments:  Arg1: -> TLS_ClientCertProvider (or NULL).
; Return:     Nothing.
; Note:       Flushes the credential cache.

Method TLS_Connection_Config.SetClientCertProvider, uses xsi, pProvider:POINTER
  SetObject xsi
  invoke AcquireSRWLockExclusive, addr [xsi].SRWLock
  m2m [xsi].pClientCertProvider, pProvider, xax
  OCall xsi.FlushCredentialCache
  invoke ReleaseSRWLockExclusive, addr [xsi].SRWLock
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.SetServerCertProvider
; Purpose:    Sets the server certificate provider reference (not owned).
; Arguments:  Arg1: -> TLS_ServerCertProvider (or NULL).
; Return:     Nothing.
; Note:       Flushes the credential cache.

Method TLS_Connection_Config.SetServerCertProvider, uses xsi, pProvider:POINTER
  SetObject xsi
  invoke AcquireSRWLockExclusive, addr [xsi].SRWLock
  m2m [xsi].pServerCertProvider, pProvider, xax
  OCall xsi.FlushCredentialCache
  invoke ReleaseSRWLockExclusive, addr [xsi].SRWLock
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.SetVerifyServerName
; Purpose:    Sets whether to verify server certificate against SNI hostname.
; Arguments:  Arg1: TRUE/FALSE.
; Return:     Nothing.

Method TLS_Connection_Config.SetVerifyServerName, uses xsi, bVerify:DWORD
  SetObject xsi
  invoke AcquireSRWLockExclusive, addr [xsi].SRWLock
  m2m [xsi].bVerifyServerName, bVerify, eax
  invoke ReleaseSRWLockExclusive, addr [xsi].SRWLock
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.SetMutualAuth
; Purpose:    Sets whether server should request client certificate (mutual authentication).
; Arguments:  Arg1: TRUE/FALSE.
; Return:     Nothing.

Method TLS_Connection_Config.SetMutualAuth, uses xsi, bMutual:DWORD
  SetObject xsi
  invoke AcquireSRWLockExclusive, addr [xsi].SRWLock
  m2m [xsi].bMutualAuth, bMutual, eax
  invoke ReleaseSRWLockExclusive, addr [xsi].SRWLock
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.SetCredentialCache
; Purpose:    Switches the credential cache on (default) or off. With the cache, the contexts of
;             this config share one SSPI credential handle per certificate and parameter set;
;             without it, every context acquires its own handle on every handshake.
; Arguments:  Arg1: TRUE/FALSE.
; Return:     Nothing.
; Note:       Flushes the credential cache. Applies to contexts that receive the config later
;             (ApplyConfig); a context keeps the credentials it has.

Method TLS_Connection_Config.SetCredentialCache, uses xsi, bCache:DWORD
  SetObject xsi
  invoke AcquireSRWLockExclusive, addr [xsi].SRWLock
  m2m [xsi].bCredentialCache, bCache, eax
  OCall xsi.FlushCredentialCache
  invoke ReleaseSRWLockExclusive, addr [xsi].SRWLock
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.FlushCredentialCache
; Purpose:    Discards the cached credentials (TLS_CredentialCache.Flush), if there is a cache.
;             Contexts that use an entry keep it until they end.
; Arguments:  None.
; Return:     Nothing.
; Note:       Call under the exclusive lock (the setters do): ApplyConfig publishes the cache
;             under the shared lock. Lock order: config lock -> cache lock.

Method TLS_Connection_Config.FlushCredentialCache, uses xsi
  SetObject xsi
  mov xax, [xsi].pCredentialCache
  .if xax != NULL
    OCall xax::TLS_CredentialCache.Flush
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.LockRead
; Purpose:    Takes the lock shared: setters of other threads wait until UnlockRead, readers do
;             not block each other. Needed for a consistent state of several fields and for the
;             owned fields pTargetName and pCipherSuites (read them directly, copy what is needed
;             before UnlockRead).
; Arguments:  None.
; Return:     Nothing.
; Note:       Not recursive: until UnlockRead the same thread must neither call LockRead again
;             nor a setter of this config (it would wait for itself).

Method TLS_Connection_Config.LockRead, uses xsi
  SetObject xsi
  invoke AcquireSRWLockShared, addr [xsi].SRWLock
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.UnlockRead
; Purpose:    Releases the shared lock taken by LockRead.
; Arguments:  None.
; Return:     Nothing.

Method TLS_Connection_Config.UnlockRead, uses xsi
  SetObject xsi
  invoke ReleaseSRWLockShared, addr [xsi].SRWLock
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.GetAllowedProtocols
; Purpose:    Returns the allowed protocol bitmask.
; Arguments:  None.
; Return:     eax = Protocol bitmask.

Method TLS_Connection_Config.GetAllowedProtocols
  SetObject xcx
  mov eax, [xcx].dAllowedProtocols
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.GetCertValidator
; Purpose:    Returns the certificate validator reference.
; Arguments:  None.
; Return:     xax -> TLS_CertValidator or NULL.
; Note:       NULL means "no explicit validator": ApplyConfig then leaves the validator of the
;             TLS_Context untouched, i.e. the default validator set by TLS_SChannelContext.Init
;             (TLS_DefaultCertValidator) stays active. The default is intentionally NOT referenced
;             here, so this object does not depend on the TLS_DefaultCertValidator object.

Method TLS_Connection_Config.GetCertValidator
  SetObject xcx
  mov xax, [xcx].pCertValidator
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.GetClientCertProvider
; Purpose:    Returns the client certificate provider reference.
; Arguments:  None.
; Return:     xax -> Provider or NULL.

Method TLS_Connection_Config.GetClientCertProvider
  SetObject xcx
  mov xax, [xcx].pClientCertProvider
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.GetServerCertProvider
; Purpose:    Returns the server certificate provider reference.
; Arguments:  None.
; Return:     xax -> Provider or NULL.

Method TLS_Connection_Config.GetServerCertProvider
  SetObject xcx
  mov xax, [xcx].pServerCertProvider
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.GetVerifyServerName
; Purpose:    Returns whether server name verification is enabled.
; Arguments:  None.
; Return:     eax = TRUE/FALSE.

Method TLS_Connection_Config.GetVerifyServerName
  SetObject xcx
  mov eax, [xcx].bVerifyServerName
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.GetMutualAuth
; Purpose:    Returns whether mutual authentication is enabled.
; Arguments:  None.
; Return:     eax = TRUE/FALSE.

Method TLS_Connection_Config.GetMutualAuth
  SetObject xcx
  mov eax, [xcx].bMutualAuth
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_Connection_Config.GetCredentialCache
; Purpose:    Returns whether the credential cache is switched on.
; Arguments:  None.
; Return:     eax = TRUE/FALSE.

Method TLS_Connection_Config.GetCredentialCache
  SetObject xcx
  mov eax, [xcx].bCredentialCache
MethodEnd

endif
