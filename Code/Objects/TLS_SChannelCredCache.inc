; ==================================================================================================
; Title:      TLS_SChannelCredCache.inc
; Author:     Kai Liebenau
; Version:    C.1.1
; Purpose:    ObjAsm credential cache of the SChannel TLS engine. TLS_SChannelContext objects that
;             use the same certificate and the same credential parameters share one SSPI
;             credential handle instead of acquiring their own on every handshake.
; Links:      - https://learn.microsoft.com/en-us/windows/win32/api/sspi/nf-sspi-acquirecredentialshandlea
;             - https://learn.microsoft.com/en-us/windows/win32/api/schannel/ns-schannel-schannel_cred
;             - https://learn.microsoft.com/en-us/windows/win32/api/schannel/ns-schannel-sch_credentials
; Notes:      Included by TLS_SChannelContext.inc after the SSPI definitions and compiled into its
;             library: applications do not load it separately. Requires TLS_Connection_Config
;             (ancestor TLS_CredentialCache) and wincrypt.inc.
;             Version C.1.1, December 2026
;               - New AcquireSChannelHandle: the only caller of AcquireCredentialsHandle, passes the
;                 credential parameters as SCH_CREDENTIALS, which SChannel requires for TLS 1.3 (O2).
;             Version C.1.0
;               - Initial release (O20 part 2, level 2).
; ==================================================================================================


ifndef SEC_E_INTERNAL_ERROR
  SEC_E_INTERNAL_ERROR      equ   80090304h
endif

TLS_THUMBPRINT_SIZE         equ   20        ;SHA-1 hash of a certificate (CERT_HASH_PROP_ID)

; --------------------------------------------------------------------------------------------------
; Structure:  TLS_CRED_ENTRY
; Purpose:    One shared SSPI credential handle and the key it was acquired with.

TLS_CRED_ENTRY struct
  pNext               POINTER     ?       ;Next entry of the list
  hCredential         CredHandle  <>      ;SSPI handle, freed only by the cache
  pAlgs               POINTER     ?       ;Copy of the cipher suite array (owned) or NULL
  dAlgCount           DWORD       ?       ;Number of ALG_IDs
  dRefCount           DWORD       ?       ;Contexts using the entry
  dUsage              DWORD       ?       ;SECPKG_CRED_INBOUND / SECPKG_CRED_OUTBOUND
  dProtocols          DWORD       ?       ;grBitEnabledProtocols
  dFlags              DWORD       ?       ;dwFlags
  dSessionLifespan    DWORD       ?       ;dwSessionLifespan
  dMinCipherStrength  DWORD       ?       ;dwMinimumCipherStrength
  dMaxCipherStrength  DWORD       ?       ;dwMaximumCipherStrength
  bHasCert            DWORD       ?       ;TRUE: Thumbprint and NotAfter are set
  bDetached           DWORD       ?       ;Removed by Flush, freed by the last Release
  NotAfter            FILETIME    <>      ;Of the certificate (clean-up of unused entries)
  Thumbprint          BYTE        TLS_THUMBPRINT_SIZE dup (?)   ;SHA-1 of the certificate
TLS_CRED_ENTRY ends


; --------------------------------------------------------------------------------------------------
; Object:     TLS_SChannelCredCache
; Purpose:    Shares SSPI credential handles between TLS_SChannelContext objects. Owned by a
;             TLS_Connection_Config (pCredentialCache): TLS_SChannelContext.ApplyConfig creates it
;             on first use, TLS_Connection_Config.Done destroys it.
; Notes:      - Key of an entry: everything that goes into the SCHANNEL_CRED - usage, SHA-1
;               thumbprint of the certificate, protocols, flags, session lifespan, cipher strengths
;               and cipher suites. A context with other values gets its own entry, never a wrong
;               one. hRootStore and mappers are not part of the key: an SCHANNEL_CRED with them
;               must not use the cache.
;             - One exclusive lock for Acquire, Release and Flush. On a miss AcquireCredentialsHandle
;               runs under the lock: parallel handshakes for the same certificate wait for one call.
;             - Clean-up: every Acquire removes the unused entries (dRefCount = 0) whose certificate
;               has expired; Release frees an entry at once when its counter drops to 0 and its
;               certificate has expired. Entries without a certificate do not expire.
;             - Flush frees the unused entries at once and detaches the used ones; their last
;               Release frees them.
;             - The owner must outlive every context that uses an entry (the config outlives the
;               connections).

Object TLS_SChannelCredCache, TLS_SChannelCredCacheID, TLS_CredentialCache
  RedefineMethod  Init,           POINTER             ; pOwner
  RedefineMethod  Done
  RedefineMethod  Flush

  VirtualMethod   Acquire,        DWORD, POINTER, POINTER, POINTER  ; dUsage, pSchannelCred, pCertContext, ppEntry
  VirtualMethod   Release,        POINTER             ; pEntry

  StaticMethod    FindEntry,      POINTER             ; pKey -> xax = TLS_CRED_ENTRY or NULL
  StaticMethod    FreeEntry,      POINTER             ; pEntry
  StaticMethod    RemoveExpired,  POINTER             ; pNow
  StaticMethod    Unlink,         POINTER             ; pEntry

  DefineVariable  pFirstEntry,    POINTER,  NULL      ; List of the entries
  DefineVariable  dEntryCount,    DWORD,    0         ; Entries in the list
  DefineVariable  dDetachedCount, DWORD,    0         ; Detached by Flush, still in use
  DefineVariable  dAcquireCount,  DWORD,    0         ; AcquireCredentialsHandle calls (statistics)
  DefineVariable  CacheLock,      SRWLOCK,  {}        ; Guards the list and all entries
ObjectEnd


; ==================================================================================================

if IMPLEMENT

; ==================================================================================================
;    AcquireCredentialsHandle
; ==================================================================================================

; --------------------------------------------------------------------------------------------------
; Procedure:  AcquireSChannelHandle
; Purpose:    Acquires an SSPI credential handle. The parameters come in an SCHANNEL_CRED (also the
;             key of the credential cache) and are passed to SChannel as SCH_CREDENTIALS: with the
;             deprecated SCHANNEL_CRED, SChannel never negotiates TLS 1.3.
; Arguments:  Arg1: dUsage - SECPKG_CRED_INBOUND (server) or SECPKG_CRED_OUTBOUND (client).
;             Arg2: -> SCHANNEL_CRED (without hRootStore and mappers).
;             Arg3: -> CredHandle that receives the handle.
; Return:     eax = SECURITY_STATUS.
; Notes:      The SCHANNEL_CRED itself is passed (TLS 1.2 at most) if
;             - it restricts the algorithms: SCH_CREDENTIALS takes no ALG_IDs, and ALG_IDs cannot
;               describe the TLS 1.3 cipher suites. The restriction is never dropped.
;             - it sets a cipher strength, which SCH_CREDENTIALS does not have.
;             - AcquireCredentialsHandle rejects the SCH_CREDENTIALS (before Windows 10 1809).
;             The enabled protocols are the same in all cases, so no other version gets enabled.

.code
AcquireSChannelHandle proc uses xbx, dUsage:DWORD, pSchannelCred:POINTER, phCredential:POINTER
  local Cred:SCH_CREDENTIALS, TlsParams:TLS_PARAMETERS, tsExpiry:TimeStamp

  mov xbx, pSchannelCred
  .if [xbx].SCHANNEL_CRED.cSupportedAlgs == 0 && \
      [xbx].SCHANNEL_CRED.dwMinimumCipherStrength == 0 && \
      [xbx].SCHANNEL_CRED.dwMaximumCipherStrength == 0
    invoke MemZero, addr TlsParams, sizeof TLS_PARAMETERS
    mov eax, [xbx].SCHANNEL_CRED.grBitEnabledProtocols
    .if eax != 0                                        ;0 = system default in both structures
      not eax                                           ;Everything that is not enabled
      mov TlsParams.grbitDisabledProtocols, eax
    .endif

    invoke MemZero, addr Cred, sizeof SCH_CREDENTIALS
    mov Cred.dwVersion, SCH_CREDENTIALS_VERSION
    m2m Cred.cCreds, [xbx].SCHANNEL_CRED.cCreds, eax
    m2m Cred.paCred, [xbx].SCHANNEL_CRED.paCred, xax
    m2m Cred.dwSessionLifespan, [xbx].SCHANNEL_CRED.dwSessionLifespan, eax
    m2m Cred.dwFlags, [xbx].SCHANNEL_CRED.dwFlags, eax
    mov Cred.cTlsParameters, 1
    lea xax, TlsParams
    mov Cred.pTlsParameters, xax

    ; ANSI package name in every build (see TLS_SChannelContext)
    invoke AcquireCredentialsHandleA, \
           NULL, \                                    ; pszPrincipal
           $OfsCStrA("Microsoft Unified Security Protocol Provider"), \ ; pszPackage (UNISP_NAME_A)
           dUsage, \                                  ; fCredentialUse
           NULL, \                                    ; pvLogonID
           addr Cred, \                               ; pAuthData
           NULL, \                                    ; pGetKeyFn
           NULL, \                                    ; pvGetKeyArgument
           phCredential, \                            ; phCredential
           addr tsExpiry                              ; ptsExpiry
    .if eax == SEC_E_OK
      ret
    .endif
  .endif

  invoke AcquireCredentialsHandleA, \
         NULL, \                                      ; pszPrincipal
         $OfsCStrA("Microsoft Unified Security Protocol Provider"), \ ; pszPackage (UNISP_NAME_A)
         dUsage, \                                    ; fCredentialUse
         NULL, \                                      ; pvLogonID
         pSchannelCred, \                             ; pAuthData
         NULL, \                                      ; pGetKeyFn
         NULL, \                                      ; pvGetKeyArgument
         phCredential, \                              ; phCredential
         addr tsExpiry                                ; ptsExpiry
  ret
AcquireSChannelHandle endp


; ==================================================================================================
;    TLS_SChannelCredCache implementation
; ==================================================================================================

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelCredCache.Init
; Purpose:    Initializes the empty cache.
; Arguments:  Arg1: -> Owner object (the TLS_Connection_Config).
; Return:     Nothing.

Method TLS_SChannelCredCache.Init, uses xsi, pOwner:POINTER
  SetObject xsi
  ACall xsi.Init, pOwner
  invoke InitializeSRWLock, addr [xsi].CacheLock
  mov [xsi].pFirstEntry, NULL
  mov [xsi].dEntryCount, 0
  mov [xsi].dDetachedCount, 0
  mov [xsi].dAcquireCount, 0
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelCredCache.Done
; Purpose:    Frees all entries (FreeCredentialsHandle).
; Arguments:  None.
; Return:     Nothing.
; Note:       By contract no entry is in use any more (the config outlives the connections). An
;             entry still in use is not freed, because its context would release freed memory;
;             DEBUG builds warn.

Method TLS_SChannelCredCache.Done, uses xbx xdi xsi
  SetObject xsi
  mov xbx, [xsi].pFirstEntry
  .while xbx != NULL
    mov xdi, [xbx].TLS_CRED_ENTRY.pNext
    .if [xbx].TLS_CRED_ENTRY.dRefCount == 0
      OCall xsi.FreeEntry, xbx
    .else
      DbgWarning "TLS_SChannelCredCache.Done - Entry still in use"
    .endif
    mov xbx, xdi
  .endw
  mov [xsi].pFirstEntry, NULL
  mov [xsi].dEntryCount, 0
  .if [xsi].dDetachedCount != 0
    DbgWarning "TLS_SChannelCredCache.Done - Detached entry still in use"
  .endif
  ACall xsi.Done
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelCredCache.Acquire
; Purpose:    Returns the entry for these credential parameters: an existing one (counter + 1) or a
;             new one with its own AcquireCredentialsHandle call. Removes the unused entries of
;             expired certificates first.
; Arguments:  Arg1: dUsage - SECPKG_CRED_INBOUND (server) or SECPKG_CRED_OUTBOUND (client).
;             Arg2: -> SCHANNEL_CRED as for AcquireSChannelHandle (without hRootStore and
;                   mappers; paCred holds the certificate of Arg3 or nothing).
;             Arg3: -> CERT_CONTEXT of the certificate in paCred or NULL.
;             Arg4: -> POINTER that receives the TLS_CRED_ENTRY (NULL on failure).
; Return:     eax = SECURITY_STATUS: SEC_E_OK, the error of AcquireCredentialsHandle,
;             SEC_E_INSUFFICIENT_MEMORY or SEC_E_INTERNAL_ERROR (no thumbprint).
; Note:       The caller copies hCredential of the entry and calls Release when it no longer uses
;             it. The caller keeps its reference to the certificate context (SChannel takes its
;             own).

Method TLS_SChannelCredCache.Acquire, uses xbx xdi xsi, dUsage:DWORD, pSchannelCred:POINTER, \
                                       pCertContext:POINTER, ppEntry:POINTER
  local Key:TLS_CRED_ENTRY, Now:FILETIME, dHashSize:DWORD, dStatus:DWORD

  SetObject xsi
  mov xax, ppEntry
  mov POINTER ptr [xax], NULL

  ; --- Key of the requested credentials (outside the lock) ---
  invoke MemZero, addr Key, sizeof TLS_CRED_ENTRY
  mov xdi, pSchannelCred
  m2m Key.dUsage, dUsage, eax
  m2m Key.dProtocols, [xdi].SCHANNEL_CRED.grBitEnabledProtocols, eax
  m2m Key.dFlags, [xdi].SCHANNEL_CRED.dwFlags, eax
  m2m Key.dSessionLifespan, [xdi].SCHANNEL_CRED.dwSessionLifespan, eax
  m2m Key.dMinCipherStrength, [xdi].SCHANNEL_CRED.dwMinimumCipherStrength, eax
  m2m Key.dMaxCipherStrength, [xdi].SCHANNEL_CRED.dwMaximumCipherStrength, eax
  m2m Key.pAlgs, [xdi].SCHANNEL_CRED.palgSupportedAlgs, xax   ;Caller's array, compared only
  m2m Key.dAlgCount, [xdi].SCHANNEL_CRED.cSupportedAlgs, eax
  .if pCertContext != NULL
    mov dHashSize, TLS_THUMBPRINT_SIZE
    invoke CertGetCertificateContextProperty, pCertContext, CERT_HASH_PROP_ID, \
                                              addr Key.Thumbprint, addr dHashSize
    .if eax == FALSE || dHashSize != TLS_THUMBPRINT_SIZE
      DbgWarning "TLS_SChannelCredCache.Acquire - No thumbprint"
      mov eax, SEC_E_INTERNAL_ERROR
      jmp @@Exit
    .endif
    mov Key.bHasCert, TRUE
    mov xax, pCertContext
    mov xax, [xax].CERT_CONTEXT.pCertInfo
    m2m Key.NotAfter.dwLowDateTime, [xax].CERT_INFO.NotAfter.dwLowDateTime, ecx
    m2m Key.NotAfter.dwHighDateTime, [xax].CERT_INFO.NotAfter.dwHighDateTime, ecx
  .endif

  invoke AcquireSRWLockExclusive, addr [xsi].CacheLock
  invoke GetSystemTimeAsFileTime, addr Now
  OCall xsi.RemoveExpired, addr Now

  ; --- Hit: share the entry ---
  OCall xsi.FindEntry, addr Key
  .if xax != NULL
    inc [xax].TLS_CRED_ENTRY.dRefCount
    mov xcx, ppEntry
    mov POINTER ptr [xcx], xax
    mov dStatus, SEC_E_OK
    jmp @@Unlock
  .endif

  ; --- Miss: new entry with its own handle (under the lock: parallel callers wait for it) ---
  mov dStatus, SEC_E_INSUFFICIENT_MEMORY
  MemAlloc sizeof TLS_CRED_ENTRY
  .if xax == NULL
    jmp @@Unlock
  .endif
  mov xbx, xax
  invoke MemClone, xbx, addr Key, sizeof TLS_CRED_ENTRY
  mov [xbx].TLS_CRED_ENTRY.pAlgs, NULL
  .if Key.pAlgs != NULL && Key.dAlgCount != 0
    mov edi, Key.dAlgCount
    shl edi, 2                                          ;* sizeof ALG_ID
    MemAlloc edi
    .if xax == NULL
      MemFree xbx
      jmp @@Unlock
    .endif
    mov [xbx].TLS_CRED_ENTRY.pAlgs, xax
    invoke MemClone, [xbx].TLS_CRED_ENTRY.pAlgs, Key.pAlgs, edi
  .endif

  lea xdi, [xbx].TLS_CRED_ENTRY.hCredential
  invoke AcquireSChannelHandle, dUsage, pSchannelCred, xdi
  mov dStatus, eax
  inc [xsi].dAcquireCount
  .if eax != SEC_E_OK
    .if [xbx].TLS_CRED_ENTRY.pAlgs != NULL
      MemFree [xbx].TLS_CRED_ENTRY.pAlgs
    .endif
    MemFree xbx
    jmp @@Unlock
  .endif

  mov [xbx].TLS_CRED_ENTRY.dRefCount, 1
  m2m [xbx].TLS_CRED_ENTRY.pNext, [xsi].pFirstEntry, xax
  mov [xsi].pFirstEntry, xbx
  inc [xsi].dEntryCount
  mov xax, ppEntry
  mov POINTER ptr [xax], xbx

@@Unlock:
  invoke ReleaseSRWLockExclusive, addr [xsi].CacheLock
  mov eax, dStatus
@@Exit:
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelCredCache.FindEntry
; Purpose:    Searches the entry with the key of pKey (all values that go into the SCHANNEL_CRED).
; Arguments:  Arg1: -> TLS_CRED_ENTRY with the key (pAlgs may point to the caller's array).
; Return:     xax -> TLS_CRED_ENTRY or NULL.
; Note:       Call under the cache lock.

Method TLS_SChannelCredCache.FindEntry, uses xbx xdi xsi, pKey:POINTER
  SetObject xsi
  mov xdi, pKey
  mov xbx, [xsi].pFirstEntry
  .while xbx != NULL
    mov eax, [xbx].TLS_CRED_ENTRY.dUsage
    cmp eax, [xdi].TLS_CRED_ENTRY.dUsage
    jne @@Next
    mov eax, [xbx].TLS_CRED_ENTRY.dProtocols
    cmp eax, [xdi].TLS_CRED_ENTRY.dProtocols
    jne @@Next
    mov eax, [xbx].TLS_CRED_ENTRY.dFlags
    cmp eax, [xdi].TLS_CRED_ENTRY.dFlags
    jne @@Next
    mov eax, [xbx].TLS_CRED_ENTRY.dSessionLifespan
    cmp eax, [xdi].TLS_CRED_ENTRY.dSessionLifespan
    jne @@Next
    mov eax, [xbx].TLS_CRED_ENTRY.dMinCipherStrength
    cmp eax, [xdi].TLS_CRED_ENTRY.dMinCipherStrength
    jne @@Next
    mov eax, [xbx].TLS_CRED_ENTRY.dMaxCipherStrength
    cmp eax, [xdi].TLS_CRED_ENTRY.dMaxCipherStrength
    jne @@Next
    mov eax, [xbx].TLS_CRED_ENTRY.bHasCert
    cmp eax, [xdi].TLS_CRED_ENTRY.bHasCert
    jne @@Next
    mov eax, [xbx].TLS_CRED_ENTRY.dAlgCount
    cmp eax, [xdi].TLS_CRED_ENTRY.dAlgCount
    jne @@Next

    ; Same certificate
    .if [xdi].TLS_CRED_ENTRY.bHasCert != FALSE
      lea xcx, [xbx].TLS_CRED_ENTRY.Thumbprint          ;xcx, xdx: no register is overwritten
      lea xdx, [xdi].TLS_CRED_ENTRY.Thumbprint          ;  by invoke (64 bit: rcx, rdx)
      invoke MemComp, xcx, xdx, TLS_THUMBPRINT_SIZE
      test eax, eax
      jnz @@Next
    .endif

    ; Same cipher suites (a missing array never matches)
    mov eax, [xdi].TLS_CRED_ENTRY.dAlgCount
    .if eax != 0
      mov xcx, [xbx].TLS_CRED_ENTRY.pAlgs
      mov xdx, [xdi].TLS_CRED_ENTRY.pAlgs
      .if xcx == NULL || xdx == NULL
        jmp @@Next
      .endif
      shl eax, 2                                        ;* sizeof ALG_ID
      invoke MemComp, xcx, xdx, eax
      test eax, eax
      jnz @@Next
    .endif

    mov xax, xbx
    jmp @@Exit

@@Next:
    mov xbx, [xbx].TLS_CRED_ENTRY.pNext
  .endw
  xor eax, eax
@@Exit:
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelCredCache.Flush
; Purpose:    Empties the cache: unused entries are freed at once, entries in use are detached and
;             freed by their last Release. Called by TLS_Connection_Config when a value that goes
;             into the credentials changes.
; Arguments:  None.
; Return:     Nothing.

Method TLS_SChannelCredCache.Flush, uses xbx xdi xsi
  SetObject xsi
  invoke AcquireSRWLockExclusive, addr [xsi].CacheLock
  mov xbx, [xsi].pFirstEntry
  mov [xsi].pFirstEntry, NULL
  mov [xsi].dEntryCount, 0
  .while xbx != NULL
    mov xdi, [xbx].TLS_CRED_ENTRY.pNext
    .if [xbx].TLS_CRED_ENTRY.dRefCount == 0
      OCall xsi.FreeEntry, xbx
    .else
      mov [xbx].TLS_CRED_ENTRY.bDetached, TRUE
      inc [xsi].dDetachedCount
    .endif
    mov xbx, xdi
  .endw
  invoke ReleaseSRWLockExclusive, addr [xsi].CacheLock
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelCredCache.FreeEntry
; Purpose:    Frees the credential handle, the cipher suite copy and the memory of an entry.
; Arguments:  Arg1: -> TLS_CRED_ENTRY (no longer in the list).
; Return:     Nothing.

Method TLS_SChannelCredCache.FreeEntry, uses xbx, pEntry:POINTER
  mov xbx, pEntry
  lea xax, [xbx].TLS_CRED_ENTRY.hCredential
  invoke FreeCredentialsHandle, xax
  .if [xbx].TLS_CRED_ENTRY.pAlgs != NULL
    MemFree [xbx].TLS_CRED_ENTRY.pAlgs
  .endif
  MemFree xbx
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelCredCache.Release
; Purpose:    Ends the use of an entry by a context. With the counter at 0 the entry is freed at
;             once if Flush detached it or its certificate has expired; otherwise it stays for the
;             next Acquire.
; Arguments:  Arg1: -> TLS_CRED_ENTRY returned by Acquire (NULL: nothing).
; Return:     Nothing.

Method TLS_SChannelCredCache.Release, uses xbx xsi, pEntry:POINTER
  local Now:FILETIME

  SetObject xsi
  mov xbx, pEntry
  .if xbx != NULL
    invoke AcquireSRWLockExclusive, addr [xsi].CacheLock
    dec [xbx].TLS_CRED_ENTRY.dRefCount
    .if ZERO?
      .if [xbx].TLS_CRED_ENTRY.bDetached != FALSE
        dec [xsi].dDetachedCount
        OCall xsi.FreeEntry, xbx
      .elseif [xbx].TLS_CRED_ENTRY.bHasCert != FALSE
        invoke GetSystemTimeAsFileTime, addr Now
        lea xcx, [xbx].TLS_CRED_ENTRY.NotAfter
        invoke CompareFileTime, xcx, addr Now
        .if SDWORD ptr eax < 0                          ;NotAfter before now: expired
          OCall xsi.Unlink, xbx
          OCall xsi.FreeEntry, xbx
        .endif
      .endif
    .endif
    invoke ReleaseSRWLockExclusive, addr [xsi].CacheLock
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelCredCache.RemoveExpired
; Purpose:    Frees the unused entries (dRefCount = 0) whose certificate has expired.
; Arguments:  Arg1: -> FILETIME with the current time (UTC).
; Return:     Nothing.
; Note:       Call under the cache lock.

Method TLS_SChannelCredCache.RemoveExpired, uses xbx xdi xsi, pNow:POINTER
  SetObject xsi
  lea xdi, [xsi].pFirstEntry                            ;xdi -> link to the current entry
  .while POINTER ptr [xdi] != NULL
    mov xbx, POINTER ptr [xdi]
    .if [xbx].TLS_CRED_ENTRY.dRefCount == 0 && [xbx].TLS_CRED_ENTRY.bHasCert != FALSE
      lea xcx, [xbx].TLS_CRED_ENTRY.NotAfter
      invoke CompareFileTime, xcx, pNow
      .if SDWORD ptr eax < 0                            ;NotAfter before now: expired
        m2m POINTER ptr [xdi], [xbx].TLS_CRED_ENTRY.pNext, xax
        dec [xsi].dEntryCount
        OCall xsi.FreeEntry, xbx
        .continue
      .endif
    .endif
    lea xdi, [xbx].TLS_CRED_ENTRY.pNext
  .endw
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_SChannelCredCache.Unlink
; Purpose:    Removes an entry from the list (it is not freed).
; Arguments:  Arg1: -> TLS_CRED_ENTRY.
; Return:     Nothing.
; Note:       Call under the cache lock.

Method TLS_SChannelCredCache.Unlink, uses xsi, pEntry:POINTER
  SetObject xsi
  lea xcx, [xsi].pFirstEntry                            ;xcx -> link to the current entry
  mov xdx, pEntry
  .while POINTER ptr [xcx] != NULL
    mov xax, POINTER ptr [xcx]
    .if xax == xdx
      mov xax, [xax].TLS_CRED_ENTRY.pNext
      mov POINTER ptr [xcx], xax
      dec [xsi].dEntryCount
      .break
    .endif
    lea xcx, [xax].TLS_CRED_ENTRY.pNext
  .endw
MethodEnd

endif
