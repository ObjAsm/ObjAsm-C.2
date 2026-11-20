; ==================================================================================================
; Title:      WinPrimer.inc
; Author:     G. Friedrich
; Version:    C.1.3
; Purpose:    ObjAsm support of WinPrimer objects.
; Notes:      Version C.1.0, October 2017
;               - Initial release.
;             Version C.1.1, February 2021
;               - Done method added. Call DestroyWindow at life end of descendents. See Note.
;             Version C.1.2, October 2021
;               - WM_GETOBJECTINSTANCE changed to BFFFh to avoid conflicts with OS control messages.
;             Version C.1.3, November 2025
;               - Non client area support: RecalcFrame and RedrawFrame methods, OnThemeChanged
;                 event (WM_THEMECHANGED). Both are used by Window.inc to install, change and
;                 remove a custom frame.
; ==================================================================================================


WM_GETOBJECTINSTANCE  equ   0BFFFh                       ;Last possible WM_APP message

;Undocumented messages sent by the "User Accessibility Hack". They must be swallowed by windows
;that paint their own non client area, otherwise the OS overpaints the custom caption and frame.
ifndef WM_NCUAHDRAWCAPTION
  WM_NCUAHDRAWCAPTION equ   00AEh
endif
ifndef WM_NCUAHDRAWFRAME
  WM_NCUAHDRAWFRAME   equ   00AFh
endif

; --------------------------------------------------------------------------------------------------
; Object:     WinPrimer
; Purpose:    Implement a base object for windows user interface descendant objects.

Object WinPrimer, WinPrimerID, Streamable
  RedefineMethod    Done
  RedefineMethod    Init,         POINTER, HWND         ;-> Owner, Window HANDLE
  RedefineMethod    Load,         $ObjPtr(Stream), PDESER_INFO
  RedefineMethod    Store,        $ObjPtr(Stream)

  VirtualMethod     RecalcFrame                         ;Force a WM_NCCALCSIZE cycle
  VirtualMethod     RedrawFrame                         ;Invalidate the non client area

  VirtualEvent      OnGetObjectInstance,  WM_GETOBJECTINSTANCE

  ;Messages forwarded to child windows
  VirtualEvent      OnPaletteIsChanging,  WM_PALETTEISCHANGING
  VirtualEvent      OnPaletteChanged,     WM_PALETTECHANGED
  VirtualEvent      OnSettingChange,      WM_SETTINGCHANGE
  VirtualEvent      OnSysColorChange,     WM_SYSCOLORCHANGE
  VirtualEvent      OnThemeChanged,       WM_THEMECHANGED

  DefineVariable    hWnd,         HWND,       0
ObjectEnd


; ==================================================================================================

if IMPLEMENT

; --------------------------------------------------------------------------------------------------
; Method:     WinPrimer.Done
; Purpose:    Destroy the window.
; Arguments:  None
; Return:     Nothing.
; Note:       Processing WM_CLOSE like
;               invoke DefWindowProc, [xsi].hWnd, WM_CLOSE, wParam, lParam
;             Calls DestroyWindow internally.

Method WinPrimer.Done, uses xsi
  SetObject xsi
;  .if [xsi].hWnd != 0
;    invoke DestroyWindow, [xsi].hWnd
;    mov [xsi].hWnd, 0
;  .endif
  ACall xsi.Done
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     WinPrimer.Init
; Purpose:    Initialize the WinPrimer object.
; Arguments:  Arg1: -> Owner object.
;             Arg2: Window HANDLE.
; Return:     Nothing.

Method WinPrimer.Init,, pOwner:POINTER, hWnd:HWND
  SetObject xcx
  m2m [xcx].hWnd, hWnd, xax
  ACall xcx.Init, pOwner
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     WinPrimer.Load
; Purpose:    Load and initialize the WinPrimer instance from a stream object. Descendant objects
;             should redefine this method and load new members.
; Arguments:  Arg1: -> Stream object.
;             Arg2: -> DesLUT object.
; Return:     xax = Previous hWnd value.

Method WinPrimer.Load, uses xsi, pStream:$ObjPtr(Stream), pDeserInfo:PDESER_INFO
  SetObject xsi
  ACall xsi.Load, pStream, pDeserInfo
  OCall pStream::Stream.BinReadX
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:    WinPrimer.OnGetObjectInstance
; Purpose:   Event procedure for WM_GETINSATNCE message. Returns the object instance if the
;            hWnd is known, calling "SendMessage hWnd, WM_GETOBJECTINSTANCE, 0, 0".
; Arguments: Arg1: First message parameter.
;            Arg2: Second message parameter.
; Return:    xax -> Object address.

Method WinPrimer.OnGetObjectInstance,, wParam:WPARAM, lParam:LPARAM
  mov xax, pSelf
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     WinPrimer.OnPaletteChanged
; Purpose:    Event handler for WM_PALETTECHANGED message.
;             This message is sent by the OS to all top-level and overlapped windows after the
;             window with the keyboard focus realizes its logical palette.
;             This message enables windows that do not have the keyboard focus to realize their
;             logical palettes and update their client areas (See also WM_QUERYNEWPALETTE).
;             Descendants of WinPrimer forward this message to their child windows.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter.
; Return:     Nothing.
; Note:       To avoid creating an infinite loop, a window that receives this message must not
;             realize its palette, unless it determines that wParam does not contain its own window
;             HANDLE.

Method WinPrimer.OnPaletteChanged,, wParam:WPARAM, lParam:LPARAM
;  SetObject xcx
;  invoke SendChildrenMessage, [xcx].hWnd, WM_PALETTECHANGED, wParam, lParam
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     WinPrimer.OnPaletteIsChanging
; Purpose:    Event handler for WM_PALETTEISCHANGING message.
;             The WM_PALETTEISCHANGING message informs applications that an application is going to
;             realize its logical palette. The application changing its palette does not wait for
;             acknowledgment of this message before changing the palette and sending the
;             WM_PALETTECHANGED message. As a result, the palette may already be changed by the time
;             an application receives this message.
;             If the application either ignores or fails to process this message and a second
;             application realizes its palette while the first is using palette indexes, there is a
;             strong possibility that the user will see unexpected colors during subsequent drawing
;             operations.
;             Descendants of WinPrimer forward this message to their child windows.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter.
; Return:     eax = Always zero (handled).
; Note:       To avoid creating an infinite loop, a window that receives this message must not
;             realize its palette, unless it determines that wParam does not contain its own window
;             HANDLE.

Method WinPrimer.OnPaletteIsChanging,, wParam:WPARAM, lParam:LPARAM
  SetObject xcx
  invoke SendChildrenMessage, [xcx].hWnd, WM_PALETTEISCHANGING, wParam, lParam
  xor eax, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     WinPrimer.OnSettingChange
; Purpose:    Event handler for WM_SETTINGCHANGE message (same as WM_WININICHANGE).
;             This message is sent to all top-level windows when the SystemParametersInfo function
;             changes a system-wide setting or when policy settings have changed.
;             Descendants of WinPrimer forward this message to their child windows.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter.
; Return:     eax = Always zero (handled).

Method WinPrimer.OnSettingChange,, wParam:WPARAM, lParam:LPARAM
  SetObject xcx
  invoke SendChildrenMessage, [xcx].hWnd, WM_SETTINGCHANGE, wParam, lParam
  xor eax, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     WinPrimer.OnSysColorChange
; Purpose:    Event handler for WM_SYSCOLORCHANGE message.
;             This message is sent to all top-level windows when a change is made to a system color
;             setting. Descendants of WinPrimer forward this message to their child windows.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter.
; Return:     Nothing.
; Note:       If the application has brushes using the existing system colors, it should delete
;             those brushes and recreate them using the new system colors.

Method WinPrimer.OnSysColorChange,, wParam:WPARAM, lParam:LPARAM
  SetObject xcx
  invoke SendChildrenMessage, [xcx].hWnd, WM_SYSCOLORCHANGE, wParam, lParam
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     WinPrimer.OnThemeChanged
; Purpose:    Event handler for WM_THEMECHANGED message.
;             The OS sends this message when the visual style has been changed. Windows that render
;             their own non client area must recalculate their metrics and repaint the frame,
;             because system metrics like SM_CYCAPTION may have changed.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter.
; Return:     eax = Always zero (handled).

Method WinPrimer.OnThemeChanged, uses xsi, wParam:WPARAM, lParam:LPARAM
  SetObject xsi
  invoke SendChildrenMessage, [xsi].hWnd, WM_THEMECHANGED, wParam, lParam
  ; the OS reloads the theme data of the parts it draws itself (menu bar, scroll bars,
  ;           system menu) only when DefWindowProc sees this message. The frame of a window that
  ;           paints its own non client area is repainted by RecalcFrame right afterwards, so
  ;           the themed caption of the OS is visible at most for one paint cycle.
  invoke DefWindowProc, [xsi].hWnd, WM_THEMECHANGED, wParam, lParam
  OCall xsi.RecalcFrame
  xor eax, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     WinPrimer.RecalcFrame
; Purpose:    Force the OS to send a WM_NCCALCSIZE message followed by a complete frame repaint.
;             Use it whenever a non client metric (caption height, border width, ...) has changed.
; Arguments:  None.
; Return:     Nothing.
; Note:       3 details are needed to make a frame change really effective:
;             1. The window manager caches the frame of a window that painted its own non client
;                area. Writing the style back marks the cached frame as invalid, so that the
;                following SetWindowPos rebuilds it instead of reusing the cached one.
;             2. SWP_NOSIZE suppresses WM_SIZE, but the client area DID change its size, because
;                the frame metrics changed. Without an explicit WM_SIZE, the Dynamic Layout is
;                never informed and all children keep their previous position.
;             3. RDW_ALLCHILDREN is needed to get rid of the pixels of the old frame.
;             4. NO RDW_UPDATENOW, in no state of the window. It forces the
;                WM_PAINT immediately AND validates the region afterwards. The paint then runs
;                with metrics that are not settled: on a window that is not shown yet on a half
;                built one, on a visible window before the menu band of DefWindowProc has been
;                laid out. In both cases the result stays valid and the artifacts of that paint
;                remain until the window is resized for the first time. Without RDW_UPDATENOW
;                the region stays invalid and the message loop paints it properly.

Method WinPrimer.RecalcFrame, uses xbx xsi
  local CRect:RECT, dWidth:DWORD, dHeight:DWORD, dChanged:DWORD, dSizeCmd:DWORD

  SetObject xsi
  .if [xsi].hWnd != 0
    ;Remember the current client size
    invoke GetClientRect, [xsi].hWnd, addr CRect
    m2m dWidth, CRect.right, eax
    m2m dHeight, CRect.bottom, eax

    ;Invalidate the cached frame (see note 1). The style is only written back if it could be
    ;read, so that a failing GetWindowLongPtr can never destroy the window style.
    invoke GetWindowLongPtr, [xsi].hWnd, GWL_STYLE
    mov xbx, xax
    .if xbx != 0
      invoke SetWindowLongPtr, [xsi].hWnd, GWL_STYLE, xbx
    .endif

    ; SWP_NOCOPYBITS. The window keeps its size here, only the frame metrics change,
    ;           so the client area moves inside the window rectangle. Without this flag the OS
    ;           preserves the old client bits, copies them to the offset of the PREVIOUS frame
    ;           geometry and marks them as valid, which leaves the client content shifted by
    ;           the difference of the two geometries. Undo: remove "or SWP_NOCOPYBITS".
    invoke SetWindowPos, [xsi].hWnd, 0, 0, 0, 0, 0, \
                         SWP_NOMOVE or SWP_NOSIZE or SWP_NOZORDER or SWP_NOACTIVATE or \
                         SWP_NOOWNERZORDER or SWP_FRAMECHANGED or SWP_NOCOPYBITS

    ;Notify the new client size (see note 2)
    invoke GetClientRect, [xsi].hWnd, addr CRect
    m2z dChanged
    mov eax, CRect.right
    .if eax != dWidth
      mov dChanged, TRUE
    .endif
    mov eax, CRect.bottom
    .if eax != dHeight
      mov dChanged, TRUE
    .endif
    .if dChanged != FALSE
      invoke IsZoomed, [xsi].hWnd
      .if eax != FALSE
        mov dSizeCmd, SIZE_MAXIMIZED
      .else
        mov dSizeCmd, SIZE_RESTORED
      .endif
      mov eax, CRect.bottom
      shl eax, 16
      mov ecx, CRect.right
      and ecx, 0FFFFh
      or eax, ecx                                       ;eax = MAKELPARAM(width, height)
      mov xbx, xax
      invoke SendMessage, [xsi].hWnd, WM_SIZE, dSizeCmd, xbx
    .endif

    ;Repaint frame and children (see note 3 and note 4)
    ; no RDW_UPDATENOW, for a visible window just as little as for an invisible one.
    ;            It forces the WM_PAINT in the middle of the frame change and validates the
    ;            region afterwards, so a paint made with metrics that are not settled yet has
    ;            the last word. The client size at that moment is not the final one: the menu
    ;            band of DefWindowProc is laid out during the WM_NCPAINT that the forced update
    ;            sends first, and anything the window draws from GetClientRect, a sunken edge
    ;            around the client area for example, lands in the wrong place and stays there,
    ;            because the region is valid from then on.
    ;            Invalidating alone is enough. The WM_PAINT is delivered by the message loop
    ;            when the frame change is complete, which is one loop pass later and invisible.
    invoke RedrawWindow, [xsi].hWnd, NULL, NULL, \
                         RDW_FRAME or RDW_INVALIDATE or RDW_ERASE or RDW_ALLCHILDREN
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     WinPrimer.RedrawFrame
; Purpose:    Invalidate and repaint the non client area without changing its metrics.
; Arguments:  None.
; Return:     Nothing.
; Note:       Window.UpdateNC is cheaper for frequent updates (flashing), since it paints directly
;             on the window DC without invalidating the client area.

Method WinPrimer.RedrawFrame, uses xsi
  SetObject xsi
  .if [xsi].hWnd != 0
    invoke IsWindowVisible, [xsi].hWnd
    .if eax != FALSE
      invoke RedrawWindow, [xsi].hWnd, NULL, NULL, RDW_FRAME or RDW_INVALIDATE or RDW_UPDATENOW
    .else
      invoke RedrawWindow, [xsi].hWnd, NULL, NULL, RDW_FRAME or RDW_INVALIDATE
    .endif
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     WinPrimer.Store
; Purpose:    Store the WinPrimer instance in a stream object. Descendant objects should redefine
;             this method and store new members.
; Arguments:  Arg1: -> Stream object.
; Return:     Nothing.

Method WinPrimer.Store, uses xsi, pStream:$ObjPtr(Stream)
  SetObject xsi
  ACall xsi.Store, pStream
  OCall pStream::Stream.BinWriteX, [xsi].hWnd
MethodEnd

endif
