; ==================================================================================================
; Title:      TLS_CertProvider.inc
; Author:     Kai Liebenau
; Version:    C.2.1
; Purpose:    ObjAsm abstract base class shared by TLS_ClientCertProvider and
;             TLS_ServerCertProvider. Holds the common certificate search state
;             (search type, search value, store name) and the shared Windows certificate
;             store lookup logic (FindCert). Concrete providers derive their respective
;             GetClientCert / GetServerCert abstract interface from the two intermediate
;             classes and reuse FindCert with the appropriate store scope.
; Links:      - https://learn.microsoft.com/en-us/windows/win32/api/wincrypt/nf-wincrypt-certopenstore
;             - https://learn.microsoft.com/en-us/windows/win32/api/wincrypt/nf-wincrypt-certfindcertificateinstore
;             - https://learn.microsoft.com/en-us/windows/win32/api/wincrypt/nf-wincrypt-cryptacquirecertificateprivatekey
; Notes:      Requires TLS_Context.inc (for TLS_SEARCH_BY_xxx constants).
;             Requires wincrypt.inc (for CERT_FIND_xxx, CERT_STORE_PROV_SYSTEM, etc.).
;             Version C.2.1
;               - FindCert checks every match instead of returning the first one. It accepts
;                 only certificates that are valid now, have the required enhanced key usage
;                 (pRequiredUsage, set by the default providers) and a private key. Of these, the
;                 one with the latest NotAfter wins (a renewed certificate next to the old one).
;               - FindCert returns NULL if no search value is set (before, a serial search
;                 dereferenced the NULL pointer).
;               - New: IsCertUsable, HasPrivateKey (taken from FindCert).
;             Version C.2.0
;               - Initial release. Extracted shared state and lookup from
;                 TLS_DefaultServerCertProvider / TLS_DefaultClientCertProvider and the
;                 former TLS_CertStoreLookup.inc helper.
; ==================================================================================================


; --------------------------------------------------------------------------------------------------
; Fallback constants (if wincrypt.inc was not included or lacks these)
; --------------------------------------------------------------------------------------------------

ifndef CERT_SYSTEM_STORE_CURRENT_USER
  CERT_SYSTEM_STORE_CURRENT_USER    equ 00010000h
endif

ifndef CERT_SYSTEM_STORE_LOCAL_MACHINE
  CERT_SYSTEM_STORE_LOCAL_MACHINE   equ 00020000h
endif

ifndef CRYPT_ACQUIRE_COMPARE_KEY_FLAG
  CRYPT_ACQUIRE_COMPARE_KEY_FLAG    equ 00000010h
endif

ifndef CRYPT_ACQUIRE_SILENT_FLAG
  CRYPT_ACQUIRE_SILENT_FLAG         equ 00000040h
endif

ifndef CRYPT_ACQUIRE_ALLOW_NCRYPT_KEY_FLAG
  CRYPT_ACQUIRE_ALLOW_NCRYPT_KEY_FLAG equ 00010000h
endif

ifndef CERT_NCRYPT_KEY_SPEC
  CERT_NCRYPT_KEY_SPEC              equ 0FFFFFFFFh
endif
ifndef CERT_STORE_OPEN_EXISTING_FLAG
  CERT_STORE_OPEN_EXISTING_FLAG     equ 00004000h
endif
ifndef CERT_STORE_READONLY_FLAG
  CERT_STORE_READONLY_FLAG          equ 00008000h
endif
ifndef CRYPT_E_NOT_FOUND
  CRYPT_E_NOT_FOUND                 equ 80092004h
endif


; --------------------------------------------------------------------------------------------------
; Object:     TLS_CertProvider
; Purpose:    Abstract base class for certificate providers. Concentrates the certificate
;             search configuration (type/value/store) and the store lookup routine that both
;             the client and the server default providers share. This class is never
;             instantiated directly; use a concrete derived provider instead.
; Notes:      - Init sets the default store name "MY".
;             - SetSearchCriteria / SetStoreName configure the lookup before GetXxxCert.
;               The setters are not synchronized: configure the provider before it is used by
;               connections (GetXxxCert runs in worker threads and only reads the settings).
;             - FindCert opens the store, searches, selects the best usable certificate and
;               closes the store. The caller frees the returned CERT_CONTEXT via
;               CertFreeCertificateContext.
;             - Search types: the thumbprint (SHA-1 hash) selects exactly one certificate and is
;               the recommended choice. The subject search is a case-insensitive substring match
;               on the subject name (e.g. "example.com" also finds "www.example.com"). The serial
;               number is unique only per issuer.
;             - pRequiredUsage: ANSI OID of the required enhanced key usage (EKU), NULL = no
;               EKU filter. The default providers set serverAuth resp. clientAuth; a certificate
;               without an EKU extension is valid for all uses.

Object TLS_CertProvider, TLS_CertProviderID, Primer
  RedefineMethod    Init,               POINTER         ; -> Owner
  RedefineMethod    Done

  VirtualMethod     SetSearchCriteria,  DWORD, POINTER  ; dSearchType, pSearchValue
  VirtualMethod     SetStoreName,       POINTER         ; pStoreName (String)
  VirtualMethod     SetStoreScope,      DWORD           ; dStoreScope (CERT_SYSTEM_STORE_xxx)
  StaticMethod      FindCert                            ; -> xax: CERT_CONTEXT or NULL
  VirtualMethod     IsCertUsable,       POINTER         ; pCertContext -> eax: TRUE / FALSE
  StaticMethod      HasPrivateKey,      POINTER         ; pCertContext -> eax: TRUE / FALSE

  DefineVariable    dSearchType,        DWORD,          0
  DefineVariable    pSearchValue,       POINTER,        NULL
  DefineVariable    pStoreName,         POINTER,        NULL    ; Default set in Init to "MY"
  DefineVariable    dStoreScope,        DWORD,          0       ; Default set in Init (CurrentUser)
  DefineVariable    pRequiredUsage,     POINTER,        NULL    ; -> ANSI EKU OID, NULL = any
ObjectEnd


; ==================================================================================================

if IMPLEMENT

; ==================================================================================================
;    TLS_CertProvider implementation
; ==================================================================================================

.const
  CStr TLS_CP_DefaultStoreName, "MY"

.code

; --------------------------------------------------------------------------------------------------
; Method:     TLS_CertProvider.Init
; Purpose:    Initialize the certificate provider with default values.
; Arguments:  Arg1: -> Owner object.
; Return:     Nothing.

Method TLS_CertProvider.Init, uses xsi, pOwner:POINTER
  SetObject xsi
  ACall xsi.Init, pOwner
  lea xax, TLS_CP_DefaultStoreName
  mov [xsi].pStoreName, xax
  mov [xsi].dStoreScope, CERT_SYSTEM_STORE_CURRENT_USER   ;Neutral default; concrete providers override
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_CertProvider.Done
; Purpose:    Cleanup the certificate provider.
; Arguments:  None.
; Return:     Nothing.

Method TLS_CertProvider.Done, uses xsi
  SetObject xsi
  ACall xsi.Done
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_CertProvider.SetSearchCriteria
; Purpose:    Configure the search type and value used to find the certificate.
; Arguments:  Arg1: Search type (TLS_SEARCH_BY_SUBJECT, TLS_SEARCH_BY_SERIAL,
;                   TLS_SEARCH_BY_THUMBPRINT).
;             Arg2: -> Search value (string for subject, CRYPT_HASH_BLOB for thumbprint,
;                   CRYPT_INTEGER_BLOB for serial).
; Return:     Nothing.

Method TLS_CertProvider.SetSearchCriteria, uses xsi, dSearchType:DWORD, pSearchValue:POINTER
  SetObject xsi
  m2m [xsi].dSearchType, dSearchType, eax
  m2m [xsi].pSearchValue, pSearchValue, xax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_CertProvider.SetStoreName
; Purpose:    Set the certificate store name to search.
; Arguments:  Arg1: -> Store name string (e.g. "MY", "ROOT").
; Return:     Nothing.
; Note:       The caller must ensure the pointer remains valid for the lifetime of this object.

Method TLS_CertProvider.SetStoreName, uses xsi, pStoreName:POINTER
  SetObject xsi
  m2m [xsi].pStoreName, pStoreName, xax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_CertProvider.SetStoreScope
; Purpose:    Set the certificate store location scope used by FindCert.
; Arguments:  Arg1: dStoreScope - Store location flags (CERT_SYSTEM_STORE_CURRENT_USER or
;                   CERT_SYSTEM_STORE_LOCAL_MACHINE, etc.).
; Return:     Nothing.

Method TLS_CertProvider.SetStoreScope, uses xsi, dStoreScope:DWORD
  SetObject xsi
  m2m [xsi].dStoreScope, dStoreScope, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_CertProvider.FindCert
; Purpose:    Search the configured Windows certificate store for the certificates matching the
;             instance search criteria (dSearchType / pSearchValue / pStoreName / dStoreScope)
;             and select the best usable one: IsCertUsable (validity period, EKU) and
;             HasPrivateKey must pass; of these, the certificate with the latest NotAfter wins.
; Arguments:  None. The store location is taken from the dStoreScope instance variable
;             (configure via SetStoreScope; default set in Init).
; Return:     xax = -> CERT_CONTEXT of the selected certificate, NULL if none is usable.
; Note:       The caller is responsible for calling CertFreeCertificateContext on the returned
;             CERT_CONTEXT when it is no longer needed. The store is opened and closed here.

Method TLS_CertProvider.FindCert, uses xbx xdi xsi
  local hStore:HANDLE, dFindType:DWORD, pFindPara:POINTER, dOpenFlags:DWORD
  local pCertSerial:POINTER, pSearchSerial:POINTER, dSerialSize:DWORD
  local pCandidateTime:POINTER

  SetObject xsi
  xor ebx, ebx                                        ;xbx = selected cert (NULL = none)

  ; Map TLS_SEARCH_BY_xxx to CERT_FIND_xxx
  .if [xsi].pSearchValue == NULL
    DbgWarning "TLS_CertProvider.FindCert - No search value"
    jmp @@Exit
  .endif
  mov eax, [xsi].dSearchType
  .if eax == TLS_SEARCH_BY_SUBJECT
    mov dFindType, CERT_FIND_SUBJECT_STR
    m2m pFindPara, [xsi].pSearchValue, xax
  .elseif eax == TLS_SEARCH_BY_THUMBPRINT
    mov dFindType, CERT_FIND_HASH
    m2m pFindPara, [xsi].pSearchValue, xax
  .elseif eax == TLS_SEARCH_BY_SERIAL
    mov dFindType, CERT_FIND_ANY                      ;Serial numbers are compared below
    mov pFindPara, NULL
  .else
    DbgWarning "TLS_CertProvider.FindCert - Unknown search type"
    jmp @@Exit
  .endif

  ; Open the system certificate store read-only. Without CERT_STORE_READONLY_FLAG the store is
  ; opened for writing, which fails with ACCESS_DENIED for non-admin accounts (e.g. a service
  ; reading LocalMachine\MY). OPEN_EXISTING avoids creating a misspelled store.
  mov eax, [xsi].dStoreScope
  or eax, CERT_STORE_READONLY_FLAG or CERT_STORE_OPEN_EXISTING_FLAG
  mov dOpenFlags, eax
  invoke CertOpenStore, CERT_STORE_PROV_SYSTEM, 0, 0, dOpenFlags, [xsi].pStoreName
  .if xax == NULL
    DbgWarning "TLS_CertProvider.FindCert - Cannot open store"
    jmp @@Exit
  .endif
  mov hStore, xax

  ; Check every match. CertFindCertificateInStore frees the context passed as pPrevCertContext,
  ; also when it returns NULL at the end => only the selected certificate is duplicated.
  xor edi, edi                                        ;xdi = current match (iteration context)
  .while TRUE
    invoke CertFindCertificateInStore, hStore, X509_ASN_ENCODING or PKCS_7_ASN_ENCODING, \
                                       0, dFindType, pFindPara, xdi
    .break .if xax == NULL
    mov xdi, xax

    .if [xsi].dSearchType == TLS_SEARCH_BY_SERIAL
      ; pSearchValue -> CRYPT_INTEGER_BLOB with the serial number (little endian, as in CERT_INFO)
      mov xax, [xdi].CERT_CONTEXT.pCertInfo
      mov ecx, [xax].CERT_INFO.SerialNumber.cbData
      mov dSerialSize, ecx
      mov xax, [xax].CERT_INFO.SerialNumber.pbData
      mov pCertSerial, xax
      mov xdx, [xsi].pSearchValue
      .continue .if ecx != [xdx].CRYPT_INTEGER_BLOB.cbData
      m2m pSearchSerial, [xdx].CRYPT_INTEGER_BLOB.pbData, xax
      invoke MemComp, pCertSerial, pSearchSerial, dSerialSize
      .continue .if eax != 0
    .endif

    ; Only a later NotAfter replaces the current selection
    .if xbx != NULL
      mov xax, [xdi].CERT_CONTEXT.pCertInfo
      lea xax, [xax].CERT_INFO.NotAfter
      mov pCandidateTime, xax
      mov xdx, [xbx].CERT_CONTEXT.pCertInfo
      lea xdx, [xdx].CERT_INFO.NotAfter
      invoke CompareFileTime, pCandidateTime, xdx
      .continue .if SDWORD ptr eax <= 0
    .endif

    OCall xsi.IsCertUsable, xdi
    .continue .if eax == FALSE
    OCall xsi.HasPrivateKey, xdi                     ;Last check: opens the key
    .continue .if eax == FALSE

    ; New selection
    .if xbx != NULL
      invoke CertFreeCertificateContext, xbx
    .endif
    invoke CertDuplicateCertificateContext, xdi
    mov xbx, xax
  .endw

  .if xbx == NULL
    DbgWarning "TLS_CertProvider.FindCert - No usable certificate found"
  .endif

  ; The selected context keeps its own reference to the store
  invoke CertCloseStore, hStore, 0

@@Exit:
  mov xax, xbx
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_CertProvider.IsCertUsable
; Purpose:    Check whether a certificate can be used for TLS: it must be valid now (NotBefore <=
;             now <= NotAfter) and, if pRequiredUsage is set, allow this enhanced key usage.
;             A certificate without EKU (extension and property) is valid for all uses.
;             Derived providers can redefine this method to add own criteria.
; Arguments:  Arg1: -> CERT_CONTEXT.
; Return:     eax = TRUE if usable, FALSE otherwise.

Method TLS_CertProvider.IsCertUsable, uses xbx xdi xsi, pCertContext:POINTER
  local dUsageSize:DWORD, dCount:DWORD, dResult:DWORD

  SetObject xsi
  mov dResult, FALSE

  ; Validity period: 0 = valid now, -1 = not yet valid, 1 = expired
  mov xax, pCertContext
  invoke CertVerifyTimeValidity, NULL, [xax].CERT_CONTEXT.pCertInfo
  .if eax != 0
    DbgWarning "TLS_CertProvider.IsCertUsable - Outside the validity period"
    jmp @@Exit
  .endif

  .if [xsi].pRequiredUsage == NULL
    mov dResult, TRUE
    jmp @@Exit
  .endif

  ; Enhanced key usage from the extension and the property (dwFlags = 0)
  mov dUsageSize, 0
  invoke CertGetEnhancedKeyUsage, pCertContext, 0, NULL, addr dUsageSize
  .if eax == FALSE || dUsageSize == 0
    jmp @@Exit
  .endif
  MemAlloc dUsageSize
  .if xax == NULL
    jmp @@Exit
  .endif
  mov xbx, xax                                        ;xbx -> CTL_USAGE (CERT_ENHKEY_USAGE)
  invoke SetLastError, 0
  invoke CertGetEnhancedKeyUsage, pCertContext, 0, xbx, addr dUsageSize
  .if eax != FALSE
    .if [xbx].CTL_USAGE.cUsageIdentifier == 0
      ; No identifiers: CRYPT_E_NOT_FOUND = valid for all uses, otherwise for none
      invoke GetLastError
      .if eax == CRYPT_E_NOT_FOUND
        mov dResult, TRUE
      .endif
    .else
      m2m dCount, [xbx].CTL_USAGE.cUsageIdentifier, eax
      mov xdi, [xbx].CTL_USAGE.rgpszUsageIdentifier
      .repeat
        invoke StrCompA, POINTER ptr [xdi], [xsi].pRequiredUsage
        .if eax == 0
          mov dResult, TRUE
          .break
        .endif
        add xdi, sizeof POINTER
        dec dCount
      .until ZERO?
    .endif
  .endif
  MemFree xbx
  .if dResult == FALSE
    DbgWarning "TLS_CertProvider.IsCertUsable - Required key usage missing"
  .endif

@@Exit:
  mov eax, dResult
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_CertProvider.HasPrivateKey
; Purpose:    Check that the private key of a certificate is available
;             (CryptAcquireCertificatePrivateKey, silent, compares the public key). The key
;             handle is released again.
; Arguments:  Arg1: -> CERT_CONTEXT.
; Return:     eax = TRUE if the private key is available, FALSE otherwise.

Method TLS_CertProvider.HasPrivateKey,, pCertContext:POINTER
  local hKey:XWORD, dKeySpec:DWORD, bCallerFree:DWORD

  m2z hKey
  m2z dKeySpec
  m2z bCallerFree
  invoke CryptAcquireCertificatePrivateKey, pCertContext, \
         CRYPT_ACQUIRE_COMPARE_KEY_FLAG or CRYPT_ACQUIRE_SILENT_FLAG or CRYPT_ACQUIRE_ALLOW_NCRYPT_KEY_FLAG, \
         NULL, addr hKey, addr dKeySpec, addr bCallerFree
  .if eax == FALSE
    DbgWarning "TLS_CertProvider.HasPrivateKey - No private key"
  .else
    ; If the caller must free the key handle, do so
    .if bCallerFree != FALSE
      .if dKeySpec == CERT_NCRYPT_KEY_SPEC
        invoke NCryptFreeObject, hKey
      .else
        invoke CryptReleaseContext, hKey, 0
      .endif
    .endif
    mov eax, TRUE
  .endif
MethodEnd

endif
