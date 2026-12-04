; ==================================================================================================
; Title:      TLS_ServerCertProvider.inc
; Author:     Kai Liebenau
; Version:    C.2.1
; Purpose:    ObjAsm abstract base class for server certificate provision (Strategy-Pattern).
;             Defines the interface that concrete server certificate provider classes must
;             implement. The TLS_Context calls GetServerCert to obtain the server certificate
;             for TLS listener operations.
; Links:      - https://learn.microsoft.com/en-us/windows/win32/seccrypto/cryptography-functions
;             - https://www.rfc-editor.org/rfc/rfc6066#section-3
; Notes:      This file requires TLS_Context.inc to be loaded (for TLS_SEARCH_BY_xxx constants).
;             Version C.2.1
;               - SNI contract of GetServerCert: checked, lowercase, zero-terminated copy of at
;                 most TLS_MAX_SNI_LENGTH characters, NULL if absent or invalid.
;             Version C.1.0
;               - Initial release.
; ==================================================================================================


TLS_MAX_SNI_LENGTH          equ   253       ;Longest host name passed to GetServerCert (DNS limit)


; --------------------------------------------------------------------------------------------------
; Object:     TLS_ServerCertProvider
; Purpose:    Abstract base class for server certificate provision.
;             Derived classes must implement GetServerCert to return a CERT_CONTEXT pointer
;             for the server certificate, or NULL if no certificate is available.
; Notes:      This is a Strategy-Pattern interface. The TLS_SChannelContext calls GetServerCert
;             during server-side handshake initialization to obtain the server certificate.
;             GetServerCert receives the SNI hostname extracted from the ClientHello. Implementations
;             can use this to select the appropriate certificate for multi-vhost servers.
;             SNI contract:
;             - pSNIHostname is NULL (dSNILen = 0) if the ClientHello has no SNI or if the name
;               is invalid. Valid: 1..TLS_MAX_SNI_LENGTH characters, labels of 1..63 characters
;               from letters, digits, '-' and '_', separated by single dots, no trailing dot.
;             - Otherwise it points to an ANSI copy in lowercase, terminated by a zero;
;               dSNILen is the length without the zero. Compare it with lowercase names.
;             - The copy is valid only during the call (copy it if needed). The name comes from
;               the client (untrusted): use it to select a certificate, not as a file name or
;               format string.
;             - GetServerCert runs in a worker thread, once per server connection, when the
;               ClientHello arrives. One provider serves all connections of a config: the
;               method must be thread-safe (FindCert only reads the settings).

Object TLS_ServerCertProvider, TLS_ServerCertProviderID, TLS_CertProvider
  VirtualAbstract   GetServerCert, POINTER, DWORD  ; pSNIHostname (see contract), dSNILen
ObjectEnd

