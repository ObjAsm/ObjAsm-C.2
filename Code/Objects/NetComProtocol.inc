; ==================================================================================================
; Title:      NetComProtocol.inc
; Author:     G. Friedrich
; Version:    C.1.4
; Purpose:    ObjAsm support of NetComProtocol objects.
; Notes:      Version C.1.4, November 2026
;               - OnDisconnected: TLS_SHUTDOWN_FAILED and the half-close cases documented.
;             Version C.1.3, November 2026
;               - OnDisconnected / OnHandshakeFailed: TLS_TRUNCATED documented.
;             Version C.1.2, November 2026
;               - IsDataComplete?: which IOJobs of the receive chains hold valid data.
;               - OnError: NULL arguments documented.
;               - OnSendQueueLow: new (send queue drained after reaching the high-water mark).
;             Version C.1.1, November 2026
;               - Allocate: failure contract documented (fail closed for TLS).
;             Version C.1.0, October 2017
;               - Initial release.
; ==================================================================================================


.code

if IMPLEMENT

; ==================================================================================================
;    NetComProtocol implementation
; ==================================================================================================

DbgSetWindowName macro
  if DEBUGGING
    local pDbgWndNameW:PSTRINGW

    mov xax, pConnection
    .if xax != NULL
      lea xcx, [xax].$Obj(NetComConnection).wName
    .else
      lea xcx, szDbgSrc
    .endif
    mov pDbgWndNameW, xcx
  endif
endm

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.Allocate
; Purpose:    Allocate a memory chunk for management data on a per Connection basis.
;             Additional related resources can be reserved here. The POINTER to the allocated memory
;             must be stored in pData member of NetComConnection.
; Arguments:  Arg1: -> NetComConnection.
; Return:     eax = Zero if succeeded, otherwise an error code.
; Note:       On failure, Allocate must free everything it has allocated; Release is not called and
;             the connection is discarded. A protocol that requires TLS must fail here if it cannot
;             create the TLS context, otherwise the connection runs in plaintext.

Method NetComProtocol.Allocate,, pConnection:$ObjPtr(NetComConnection)
  ANNOTATION use:pConnection
  DbgSetWindowName

;  DbgText "NetComProtocol.Allocate", pDbgWndNameW
  xor eax, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.AddToBlackList
; Purpose:    Add an address to the BlackList.
; Arguments:  Arg1: -> NETCOMADDR.
;             Arg2: Flags.
; Return:     eax -> New ListEntry.

Method NetComProtocol.AddToBlackList,, pAddr:PNETCOMADDR
  SetObject xcx
  ?mov xdx, pAddr
  OCall [xcx].BlackList::NetComAddrCollection.Insert, xdx
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.Done
; Purpose:    Finalize this object.
; Arguments:  None.
; Return:     Nothing.

Method NetComProtocol.Done, uses xsi
  SetObject xsi
;  invoke StrDispose, [xsi].pLocalHostSrvName
  OCall [xsi].BlackList::NetComAddrCollection.Done
  ACall xsi.Done
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.Init
; Purpose:    Initialize this object.
; Arguments:  Arg1: -> Owner object.
; Return:     eax = Zero if succeeded, otherwise an error code.

Method NetComProtocol.Init, uses xsi, pOwner:POINTER
  SetObject xsi
  ?mov xdx, pOwner
  ACall xsi.Init, xdx
  OCall [xsi].BlackList::NetComAddrCollection.Init, xsi, 10, 10, COL_MAX_CAPACITY
  xor eax, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.IsDataComplete?
; Purpose:    A NetComConnection object will call this method to determine if we have received at
;             least one complete packet, given the rules of your Protocol. This is where your
;             derived Object examines the received data looking to find a valid Delimiter and doing
;             protocol enforcement.
; Arguments:  Arg1: -> NetComConnection.
;             Arg2: -> IOJOB
; Return:     eax = ERROR_BAD_PROTOCOL - The buffer content is not following our protocol -
;                                        the client will get booted for this offence.
;                   ERROR_USER_QUIT    - The user sent a nice QUIT message using our protocol -
;                                        the client will get booted for this.
;                   Positive INT32     - This many bytes are valid buffer information.
;                   Zero               - We need more data.
; Note:       Zero length packets are NOT passed from the connection to the protocol.
;             Non-TLS: while IsDataComplete? and ProcessData run, the RcvIOJobChain holds only
;             completed IOJobs (the next receive is queued afterwards). Code that scans the chain
;             at any other time must skip IOJobs without IOF_JOB_COMPLETED.
;             TLS: the decrypted data is in the PlaintextChain; the RcvIOJobChain holds ciphertext.

Method NetComProtocol.IsDataComplete?,, pConnection:$ObjPtr(NetComConnection), pIOJob:PIOJOB
  ANNOTATION use:pConnection pIOJob
  DbgSetWindowName

  DbgText "NetComProtocol.IsDataComplete?", pDbgWndNameW
  xor eax, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.IsBlackListed?
; Purpose:    Check if an address is in a List (DataCollection).
; Arguments:  Arg1: -> NETCOMADDR to be checked for.
; Return:     eax = Found condition (TRUE/FALSE).
;             ecx = Index in the range [0..Count]. If the ListEntry is not found, ecx is set to the
;                   index where the ListEntry would be placed if inserted.
; ToDo:       Add CIDR matching.

Method NetComProtocol.IsBlackListed?,, pAddr:PNETCOMADDR
  SetObject xcx
  ?mov xdx, pAddr
  OCall [xcx].BlackList::NetComAddrCollection.Search, xdx
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.OnAccepted
; Purpose:    An inbound connection 'accept' has completed.
; Arguments:  Arg1: -> NetComConnection.
; Return:     Nothing.

Method NetComProtocol.OnAccepted,, pConnection:$ObjPtr(NetComConnection)
  ANNOTATION use:pConnection
  DbgSetWindowName

;  DbgText "NetComProtocol.OnAccepted", pDbgWndNameW
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.OnClosed
; Purpose:    A connection has, for whatever reason, been terminated.
;             You can override this, perhaps to release extra per connection resources.
; Arguments:  Arg1: -> NetComConnection.
; Return:     Nothing.

Method NetComProtocol.OnClosed,, pConnection:$ObjPtr(NetComConnection)
  ANNOTATION use:pConnection
  DbgSetWindowName

;  DbgText "NetComProtocol.OnClosed", pDbgWndNameW
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.OnConnected
; Purpose:    An outbound connection attempt has completed.
; Arguments:  Arg1: -> NetComConnection.
; Return:     Nothing.

Method NetComProtocol.OnConnected,, pConnection:$ObjPtr(NetComConnection)
  DbgSetWindowName

;  DbgText "NetComProtocol.OnConnected", pDbgWndNameW

  ;Queue a read to recognize a remote disconnect
  OCall pConnection::NetComConnection.QueueReceive
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.OnDisconnected
; Purpose:    An established connection has been disconnected.
; Arguments:  Arg1: -> NetComConnection.
;             Arg2: Disconnect direction = SD_RECEIVE(0)/SD_SEND(1)/SD_BOTH(2)
;             Arg3: Operation result: NO_ERROR, the error of a failed shutdown, or TLS_TRUNCATED:
;                   the peer ended a TLS connection with a FIN but without close_notify. Data it
;                   sent last can be missing. A protocol that frames messages by the end of the
;                   connection must treat this as an error. Many peers skip close_notify, so it
;                   is not necessarily an attack. This also applies after our own close_notify
;                   (Disconnect): until the peer's close_notify, its data is still delivered.
;                   TLS_SHUTDOWN_FAILED: our close_notify could not be sent, the connection was
;                   shut down with a TCP FIN only.
; Return:     Nothing.

Method NetComProtocol.OnDisconnected,, pConnection:$ObjPtr(NetComConnection), \
                                       dDirection:DWORD, dResult:DWORD
  ANNOTATION use:pConnection
  DbgSetWindowName

;  DbgText "NetComProtocol.OnDisconnected", pDbgWndNameW
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.OnError
; Purpose:    Error notification handler.
; Arguments:  Arg1: -> NetComConnection. NULL for listener errors (NetComEngine.StartListening).
;             Arg2: -> IOJob, or NULL for errors without an IO operation (timeouts, TLS errors,
;                   receive limit). The connection then handles the error itself.
;             Arg3: Error code.
; Return:     eax = Command (PROT_CMD_NONE, PROT_CMD_DESTROY, ...), only used if Arg2 != NULL.

Method NetComProtocol.OnError,, pConnection:$ObjPtr(NetComConnection), pIOJob:PIOJOB, dError:DWORD
  ANNOTATION use:pConnection dError
  DbgSetWindowName

;  DbgDec dError, "NetComProtocol.OnError", pDbgWndNameW
  mov xcx, pIOJob
  .if xcx == NULL
    mov eax, PROT_CMD_NONE
    ExitMethod
  .endif

  movzx eax, [xcx].IOJOB.wOperation
  .if eax == IOJOB_ACCEPT
    mov eax, PROT_CMD_DESTROY
  .elseif eax == IOJOB_CONNECT
    mov eax, PROT_CMD_DESTROY
  .elseif eax == IOJOB_SEND
    mov eax, PROT_CMD_DESTROY
  .elseif eax == IOJOB_RECV
    mov eax, PROT_CMD_DESTROY
  .else
    mov eax, PROT_CMD_DESTROY
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.OnSendQueueLow
; Purpose:    The send queue of a connection has drained to its low-water mark (dSndLowWtrMrk)
;             after it had reached the high-water mark (dSndHighWtrMrk). Called once per cycle by
;             a worker with the connection CritSect held. Typical use: resume a source that was
;             paused while this connection could not send fast enough (proxy backpressure).
; Arguments:  Arg1: -> NetComConnection.
; Return:     Nothing.

Method NetComProtocol.OnSendQueueLow,, pConnection:$ObjPtr(NetComConnection)
  ANNOTATION use:pConnection
  DbgSetWindowName
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.OnTimeouted
; Purpose:    A connection timeout occurs.
; Arguments:  Arg1: -> NetComConnection.
; Return:     eax = PROT_CMD_NONE, PROT_CMD_DISCONNECT, PROT_CMD_DESTROY.

Method NetComProtocol.OnTimeouted,, pConnection:$ObjPtr(NetComConnection)
  ANNOTATION use:pConnection
  DbgSetWindowName

;  DbgText "NetComProtocol.OnTimeouted", pDbgWndNameW
  mov eax, PROT_CMD_DISCONNECT
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.OnHandshakeComplete
; Purpose:    TLS handshake completed successfully. Override in derived classes to handle the event.
; Arguments:  Arg1: -> NetComConnection.
; Return:     Nothing.

Method NetComProtocol.OnHandshakeComplete,, pConnection:$ObjPtr(NetComConnection)
  ANNOTATION use:pConnection
  DbgSetWindowName

;  DbgText "NetComProtocol.OnHandshakeComplete", pDbgWndNameW
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.OnHandshakeFailed
; Purpose:    TLS handshake failed. Override in derived classes to handle the event.
; Arguments:  Arg1: -> NetComConnection.
;             Arg2: Error code: SECURITY_STATUS of the failed SSPI call or a TLS_xxx code, e.g.
;                   TLS_HANDSHAKE_TIMEOUT, or TLS_TRUNCATED when the peer closed the connection
;                   during the handshake (FIN).
; Return:     Nothing.

Method NetComProtocol.OnHandshakeFailed,, pConnection:$ObjPtr(NetComConnection), dError:DWORD
  ANNOTATION use:pConnection dError
  DbgSetWindowName

;  DbgText "NetComProtocol.OnHandshakeFailed", pDbgWndNameW
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.OnConfigureTLS
; Purpose:    Called synchronously before the TLS handshake starts (both client and server side).
;             Override in derived classes to return a TLS_Connection_Config object that will be
;             applied to the connection's TLS_Context before StartClientHandshake/StartServerHandshake.
; Arguments:  Arg1: -> NetComConnection.
; Return:     xax -> TLS_Connection_Config or NULL (NULL = use current TLS_Context defaults).

Method NetComProtocol.OnConfigureTLS,, pConnection:$ObjPtr(NetComConnection)
  ANNOTATION use:pConnection
  xor eax, eax                                         ;NULL = no explicit config
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.ProcessData
; Purpose:    A client has finished sending us data, now we have to do something with that data.
; Arguments:  Arg1: -> NetComConnection.
;             Arg2: Delimiter index found in NetComProtocol.IsDataComplete?.
; Return:     eax = Number of processed bytes.

Method NetComProtocol.ProcessData,, pConnection:$ObjPtr(NetComConnection), dDelimiterIndex:DWORD
  ANNOTATION use:pConnection
  DbgSetWindowName

;  DbgText "NetComProtocol.ProcessData", pDbgWndNameW
  mov eax, dDelimiterIndex
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     NetComProtocol.Release
; Purpose:    Release the memory chunk allocated with Allocate. Additional resources must be freed
;             here.
; Arguments:  Arg1: -> NetComConnection.
; Return:     Nothing.

Method NetComProtocol.Release,, pConnection:$ObjPtr(NetComConnection)
  ANNOTATION use:pConnection
  DbgSetWindowName

;  DbgText "NetComProtocol.Release", pDbgWndNameW
MethodEnd

endif
