; ==================================================================================================
; Title:      TLS_CertValidator.inc
; Author:     Kai Liebenau
; Version:    C.2.1
; Purpose:    ObjAsm abstract base class for TLS certificate validation (Strategy-Pattern).
;             Defines the interface that custom validation classes must implement.
; Links:      - https://learn.microsoft.com/en-us/windows/win32/api/wincrypt/nf-wincrypt-certgetcertificatechain
;             - https://learn.microsoft.com/en-us/windows/win32/api/wincrypt/nf-wincrypt-certverifycertificatechainpolicy
; Notes:      Version C.2.1
;               - ValidateEx and ValidateClientEx: the peer certificate together with the
;                 TLS_Context and the NetComConnection, so a validator can decide per connection
;                 and hand the peer identity to the protocol. The base implementations forward to
;                 Validate / ValidateClient, existing validators keep working.
;             Version C.1.0
;               - Initial release.
; ==================================================================================================


; --------------------------------------------------------------------------------------------------
; Object:     TLS_CertValidator
; Purpose:    Abstract base class for certificate validation (Strategy-Pattern).
;             Defines the Validate method that derived classes must implement to perform
;             certificate chain validation. The caller passes a PCCERT_CONTEXT and expects
;             an HRESULT return value (S_OK = success, error HRESULT = failure reason).
;             TLS_SChannelContext.ValidatePeer calls ValidateEx (client side, server certificate)
;             or ValidateClientEx (server side with mutual authentication, client certificate)
;             after the handshake and before the session becomes usable. The base
;             implementations forward to Validate / ValidateClient, so a validator overrides
;             either the short methods (certificate only) or the Ex methods (certificate,
;             TLS_Context and NetComConnection).
;             Rules for derived validators:
;               - Return S_OK to accept the peer. Any other value rejects it (fail closed): the
;                 handshake ends with TLS_CERTIFICATE_INVALID, the value is stored in dLastError
;                 and passed to OnHandshakeFailed. Do not call Disconnect, the context does it.
;               - The CERT_CONTEXT is only valid during the call. Keep it with
;                 CertDuplicateCertificateContext.
;               - The call runs on a worker thread inside the critical section of the
;                 connection. A validator shared via TLS_Connection_Config is called by several
;                 worker threads at the same time: keep its own data immutable or protect it.
;               - Neither the context nor the config owns the validator: it must outlive all
;                 connections that use it.
;               - Per-connection results belong to the connection, e.g. the protocol data in
;                 [pConnection].pData.
;               - To keep the default checks, derive from TLS_DefaultCertValidator and call
;                 ACall xsi.ValidateEx / ValidateClientEx first.
;               - Never call an Ex method from Validate / ValidateClient (endless recursion with
;                 the base implementations).
; Notes:      This is a pure abstract class - Validate must be overridden by derived classes.

Object TLS_CertValidator, TLS_CertValidatorID, Primer
  VirtualAbstract   Validate,         POINTER, POINTER ; pCertContext, pszServerName (ANSI or NULL) -> HRESULT in eax
  VirtualMethod     ValidateClient,   POINTER          ; pCertContext (client cert, server side) -> HRESULT in eax
  VirtualMethod     ValidateEx,       POINTER, POINTER, POINTER, POINTER  ; pCertContext, pszServerName, pTLSContext, pConnection -> HRESULT in eax
  VirtualMethod     ValidateClientEx, POINTER, POINTER, POINTER           ; pCertContext, pTLSContext, pConnection -> HRESULT in eax
ObjectEnd


; ==================================================================================================

if IMPLEMENT

; ==================================================================================================
;    TLS_CertValidator implementation
; ==================================================================================================

; --------------------------------------------------------------------------------------------------
; Method:     TLS_CertValidator.ValidateClient
; Purpose:    Validates a CLIENT certificate (server side, mutual authentication).
;             Default implementation: delegates to Validate without hostname, so existing
;             validators keep working. Override it to apply client specific rules
;             (e.g. AUTHTYPE_CLIENT / Client Authentication EKU).
; Arguments:  Arg1: -> CERT_CONTEXT of the client certificate.
; Return:     eax = HRESULT (S_OK on success).

Method TLS_CertValidator.ValidateClient, uses xsi, pCertContext:POINTER
  SetObject xsi
  OCall xsi.Validate, pCertContext, NULL
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_CertValidator.ValidateClientEx
; Purpose:    Validates a CLIENT certificate (server side, mutual authentication) with access to
;             the TLS context and the connection. Called by TLS_SChannelContext.ValidatePeer.
;             Default implementation: delegates to ValidateClient.
;             Override it to decide per connection (e.g. remote address, protocol) or to store
;             the client identity in the protocol data of the connection.
; Arguments:  Arg1: -> CERT_CONTEXT of the client certificate (valid during the call only).
;             Arg2: -> TLS_Context of the connection.
;             Arg3: -> NetComConnection.
; Return:     eax = HRESULT (S_OK on success).

Method TLS_CertValidator.ValidateClientEx, uses xsi, pCertContext:POINTER, pTLSContext:POINTER, \
                                                    pConnection:POINTER
  SetObject xsi
  OCall xsi.ValidateClient, pCertContext
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     TLS_CertValidator.ValidateEx
; Purpose:    Validates a SERVER certificate (client side) with access to the TLS context and the
;             connection. Called by TLS_SChannelContext.ValidatePeer.
;             Default implementation: delegates to Validate.
;             Override it to decide per connection, e.g. certificate pinning per target.
; Arguments:  Arg1: -> CERT_CONTEXT of the server certificate (valid during the call only).
;             Arg2: -> ANSI server name for the CN/SAN check or NULL (no name check). It is never
;                   NULL while the context verifies the server name (bVerifyServerName).
;             Arg3: -> TLS_Context of the connection.
;             Arg4: -> NetComConnection.
; Return:     eax = HRESULT (S_OK on success).

Method TLS_CertValidator.ValidateEx, uses xsi, pCertContext:POINTER, pszServerName:POINTER, \
                                              pTLSContext:POINTER, pConnection:POINTER
  SetObject xsi
  OCall xsi.Validate, pCertContext, pszServerName
MethodEnd

endif
