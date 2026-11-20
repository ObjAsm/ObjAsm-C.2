; ==================================================================================================
; Title:      Window.inc
; Author:     G. Friedrich
; Version:    C.1.3
; Purpose:    ObjAsm support of Window objects.
; Notes:      Version C.1.0, October 2017
;               - Initial release.
;             Version C.1.1, January 2020
;               - Dynamic Layout support added.
;             Version C.1.2, January 2022
;               - Dynamic Layout flags modified and functionality extended.
;             Version C.1.3, November 2025
;               - Non Client (NC) area customization added: caption height, border width, colors,
;                 gradients, icon, text alignment, caption buttons, hot tracking, bottom band,
;                 hazard stripes, caption tape and frame flashing. See the notes below.
;               - Window.DefProc added. The non client event procedures route the messages they
;                 do not consume through this method, so that a descendant can replace
;                 DefWindowProc with the default procedure its window class needs.
;               - MDI support: the custom frame is suspended while a child window is maximized,
;                 child windows get no invisible DWM frame margins and no menu bar handling
;                 (NCKeepsMenu ignores NCF_KEEP_MENU for them).
;               - Scroll bars (WS_VSCROLL, WS_HSCROLL) supported by the custom frame: their space
;                 is reserved, the OS paints them clipped to their own area and the hit test
;                 reports them.
;               - Menu band: background color from the menu (NCMenuBarColor) instead of a pixel
;                 sample, and the band is filled before the OS paints it. Fixes the black line
;                 below the band. NCPaintMdiButtons repaints the buttons of a maximized MDI
;                 child, which the OS draws with a black margin.
;               - SetNCTheme takes the activation state of an MDI child from its MDI client,
;                 the first child no longer starts inactive.
;               - OnNcCalcSize returns WVR_VALIDRECTS with a 1 pixel valid area instead of
;                 WVR_REDRAW. The OS copied the client content to the top left corner of the
;                 window rectangle on frame changes, which left the child windows shifted.
; ==================================================================================================


;Dynamic Layout:
; Links:
; - https://docs.microsoft.com/en-us/cpp/mfc/dynamic-layout?view=vs-2019
;
; Notes:
; - Make sure that the window has the following window styles set:
;     WS_CAPTION, WS_SIZEBOX, WS_POPUP, WS_THICKFRAME.
; - Avoid control superposition. It leads to ugly glitches and deteriorates the usability
; - To setup a Dynamic Layout, create in writable memory a sequence of structures:
;     DL_HEADER + n * DL_CHILD_INFO
;   where n is the number of controls in the window.
;   The initialization is done calling InitWindow. This method is called by Dialogs
;   automatically.
;   The DL_CHILD_INFO sequence order corresponds to the window tab sequence order.
; - Depending on the flags set in the DL_HEADER.dFlags field, additional information must be set.
;     DLF_LIMIT_MIN => MinSize.cx_ & MinSize.cy
;     DLF_LIMIT_MAX => MaxSize.cx_ & MaxSize.cy
; - If the gripper is added using the DLF_ADD_GRIPPER flag, no explicit DL_CHILD_INFO is needed.
;   The gripper is not controlled by the resizing rules. Check always that it doesn't overlap
;   other controls.
; - Layout information is not serialized. It can be reconstructed during initialization.
; - Set CS_HREDRAW and CS_VREDRAW flags in the WNDCLASSEX to redraw the complete client area.
;   this avoids flickering when resized from the left edge (WM_MOVE!! + WM_SIZE).
; - Don't set WS_MINIMIZE and WS_MAXIMIZE. They lead to wrong calculations on startup.


;Non Client area:
; Notes:
; - The custom NC rendering is OFF as long as Window.pNCTheme is NULL. In that case all NC
;   messages are forwarded to DefWindowProc and the window looks like any other OS window.
; - To switch it on, fill a NC_THEME structure (it may reside in constant memory, it is never
;   written by the object) and call
;     OCall pWindow::Window.SetNCTheme, addr MyTheme
;   SetNCTheme triggers a WM_NCCALCSIZE cycle, so it can be called at any time, also while the
;   window is already visible. SetNCTheme with NULL gives the window back to the OS.
; - The window must own the styles that the OS uses to size the frame:
;     WS_OVERLAPPED or WS_CAPTION or WS_SYSMENU or WS_THICKFRAME or WS_MINIMIZEBOX or WS_MAXIMIZEBOX
;   The caption, the frame and the buttons are painted by this object, the OS still provides the
;   snap behavior and the sizing logic.
; - Set CS_HREDRAW and CS_VREDRAW in the WNDCLASSEX to avoid artifacts while resizing.
; - A zero value in a NC_THEME metric field selects the corresponding system metric, so a theme
;   that only defines colors follows the OS DPI scaling automatically.
; - The NC_THEME structure is shared and read only. All variable data (hot item, pushed item,
;   active and flashing state, caption font) lives in the Window instance.
; - Descendants that handle WM_TIMER do NOT need to forward anything: the frame flashing uses a
;   TIMERPROC callback (NCFlashProc), not the window procedure.
; - Descendants that redefine OnMouseMove or OnLButtonUp MUST forward the message to the ancestor
;   with ACall, otherwise the caption buttons stay pressed when the mouse is dragged out of them.
;
; - Geometry, the point the whole implementation turns on:
;   The window rectangle of a RESTORED window is larger than the window one sees. The resizing
;   border on the left, the right and the bottom side is invisible, the OS draws nothing there
;   and the DWM reports the difference as the frame margins. A window that paints its own frame
;   paints the whole rectangle, so without a countermeasure it suddenly looks bigger than before.
;   NCF_KEEP_SIZE is that countermeasure: the margins become the inset of the visible frame
;   (NC_METRICS dOffsetX / dOffsetY / dOffsetB, the top margin is zero) and a window region
;   clips them away. The window keeps the size it had, the border sits where the border of a
;   native window sits, and client area and menu bar start right behind it.
;   The price of the region: the window has no drop shadow and no rounded corners from the DWM,
;   and the clipped margins receive no mouse input, which is why the area that answers with a
;   sizing hit code lies inside the visible frame (NC_GRAB_WIDTH).
;   A MAXIMIZED window is the mirror image: the OS inflates its rectangle by the sizing frame
;   instead of hiding it, the same three offsets take that up and the border becomes zero, just
;   like the frame of a native maximized window.
;
; - Menu bar: the menu of a window is part of the NON CLIENT area. Its band is reserved by
;   DefWindowProc in WM_NCCALCSIZE and it is painted by DefWindowProc while processing WM_NCPAINT.
;   A window that takes the frame over therefore loses its menu, it has neither space nor a
;   painter any more.
;   NCF_KEEP_MENU solves this: DefWindowProc calculates and paints the frame first, including the
;   menu bar, and the object corrects the difference between the system metrics and the theme
;   metrics afterwards and paints its caption over the system caption. Everything below the
;   caption band (menu bar included) is left to the OS, also in the hit test.
;   The repaint of the OS is clipped to the menu band and to the inner frame, so it can neither
;   overpaint the custom border nor leave remainders of its own frame band in the client area.
;   Two consequences cannot be negotiated, DefWindowProc owns that band:
;     - It places the band at the bottom of the NATIVE caption. The caption band of the theme
;       therefore follows the native height whenever NCF_KEEP_MENU is set, a different
;       dCaptionHeight would put the menu inside the caption or leave an unpainted strip.
;     - It insets the band by its own frame width. Whatever stays free beside it is filled by
;       NCFillMenuGaps with the color read out of the band itself.
;   The alternative used by most applications with a custom frame is to drop the OS menu bar and
;   to place a menu like control (toolbar, rebar) in the client area.
;
; - MDI applications. The frame window of an MdiApp is an ordinary overlapped window and takes a
;   theme like any other Window descendant, NCF_KEEP_MENU included: the system icon and the
;   caption buttons that appear while a child is maximized are inserted by the OS as real items
;   into the menu of the frame, so they lie inside the menu band and are painted by the OS.
;   MDI child windows need two things. The default procedure of a child is DefMDIChildProc, not
;   DefWindowProc, which is what Window.DefProc exists for, and the authoritative activation
;   signal of a child is WM_MDIACTIVATE, not WM_NCACTIVATE. MdiApp.inc redefines both.
;   While a child window is MAXIMIZED the custom rendering switches itself off, see the note at
;   NCIsEnabled. NCF_KEEP_MENU has no meaning for a child window and is ignored (NCKeepsMenu),
;   so the NCT_FLAGS_xxx sets of the static themes can be used for child windows unchanged.
;   MDI children usually carry WS_VSCROLL and WS_HSCROLL. These scroll bars belong to the non
;   client area and are supported by the custom frame, see NCReserveScrollBars.


;Dynamic Layout flags
DLF_LOAD_MIN_X      equ   BIT00   ;Load minimal width from template width
DLF_LOAD_MIN_Y      equ   BIT01   ;Load minimal height from template height
DLF_LOAD_MAX_X      equ   BIT02   ;Load maximal width from template width
DLF_LOAD_MAX_Y      equ   BIT03   ;Load maximal height from template height

DLF_LIMIT_MIN_X     equ   BIT04   ;Limit the minimal width
DLF_LIMIT_MIN_Y     equ   BIT05   ;Limit the minimal height
DLF_LIMIT_MAX_X     equ   BIT06   ;Limit the maximal width
DLF_LIMIT_MAX_Y     equ   BIT07   ;Limit the maximal height

DLF_ADD_GRIPPER     equ   BIT08   ;If this flag is used, add an additional DL_CHILD_INFO struc

;Convenience flags
DLF_LOAD_MIN        equ   DLF_LOAD_MIN_X or DLF_LOAD_MIN_Y
DLF_LOAD_MAX        equ   DLF_LOAD_MAX_X or DLF_LOAD_MAX_Y
DLF_LOAD_MINMAX     equ   DLF_LOAD_MIN or DLF_LOAD_MAX
DLF_LIMIT_MIN       equ   DLF_LIMIT_MIN_X or DLF_LIMIT_MIN_Y
DLF_LIMIT_MAX       equ   DLF_LIMIT_MAX_X or DLF_LIMIT_MAX_Y
DLF_LIMIT_MINMAX    equ   DLF_LIMIT_MIN or DLF_LIMIT_MAX
DLF_LIMIT_MINMAX_X  equ   DLF_LIMIT_MIN_X or DLF_LIMIT_MAX_X
DLF_LIMIT_MINMAX_Y  equ   DLF_LIMIT_MIN_Y or DLF_LIMIT_MAX_Y

IDC__GRIPPER_       equ   -1


DL_CHILD_INFO struct
  ChangeInfo      RECT    {}          ;Input: 0 = no change, 100 = full change
  PositionInfo    RECT    {}          ;Used internally, x & y parent relative coords, width & height
DL_CHILD_INFO ends
PChildWndInfo typedef ptr DL_CHILD_INFO

DL_HEADER struct
  dFlags          DWORD   ?           ;DLF_xxx
  MinSize         POINT   {}          ;Input: Min client width & height
  MaxSize         POINT   {}          ;Input: Max client width & height
  IniSize         POINT   {}          ;Used internally, don't fill it
  dChildCount     DWORD   ?           ;Used internally, don't fill it
  ChildInfo       DL_CHILD_INFO 0 dup (?)  ;-> As many structures as Window children are present
DL_HEADER ends
PDL_HEADER typedef ptr DL_HEADER


;Non Client area flags (NC_THEME.dFlags)
NCF_ENABLED         equ   BIT00   ;Enable the custom non client area rendering
NCF_SHOW_ICON       equ   BIT01   ;Draw the window icon on the left side of the caption
NCF_SHOW_TEXT       equ   BIT02   ;Draw the window text on the caption
NCF_CENTER_TEXT     equ   BIT03   ;Center the window text instead of left aligning it
NCF_GRADIENT        equ   BIT04   ;Fill the caption with a vertical gradient (Clr1 -> Clr2)
NCF_BTN_MINIMIZE    equ   BIT05   ;Draw and handle the minimize button
NCF_BTN_MAXIMIZE    equ   BIT06   ;Draw and handle the maximize/restore button
NCF_BTN_CLOSE       equ   BIT07   ;Draw and handle the close button
NCF_SIZEABLE        equ   BIT08   ;Return sizing hit codes on the frame borders
NCF_HAZARD_STRIPES  equ   BIT09   ;Overlay diagonal stripes on the caption background
NCF_BOTTOM_BAND     equ   BIT10   ;Reserve dBottomHeight pixels at the bottom of the frame
NCF_FLAT_BORDER     equ   BIT11   ;Draw the outer frame line in the text color (1 pixel)
NCF_SQUARE_CORNERS  equ   BIT12   ;Suppress the rounded corners of the DWM (Windows 11)
NCF_KEEP_SIZE       equ   BIT13   ;Keep the visible window size when the theme is installed
NCF_KEEP_MENU       equ   BIT14   ;Keep the menu bar of the window. See note in the header.
NCF_MDL2_GLYPHS     equ   BIT15   ;Draw the caption glyphs with the font the OS uses itself
                                  ;  ("Segoe MDL2 Assets", available since Windows 8.1). Without
                                  ;  this flag the glyphs are drawn with lines and rectangles.
NCF_CAPTION_TAPE    equ   BIT16   ;Hazard tape in the two areas that stay free beside the
                                  ;  caption text, instead of over the whole caption like
                                  ;  NCF_HAZARD_STRIPES. Striped with dClrStripe directly on the
                                  ;  caption background, so the space between the stripes is
                                  ;  that background in every state, flashing included. Only
                                  ;  drawn while the window has a title; combine it with
                                  ;  NCF_CENTER_TEXT to get tape on both sides.
NCF_CAPTION_CHEVRON equ   BIT17   ;Chevrons instead of diagonal stripes in those two areas,
                                  ;  pointing away from the caption text:
                                  ;    [ ] <<<<< Caption >>>>> [ ] [ ] [ ]
                                  ;  Same ribbon, same color and the same conditions as
                                  ;  NCF_CAPTION_TAPE. Both flags occupy the same space, so
                                  ;  this one wins if a theme sets them together.

;Convenience flags
NCF_BTN_HELP        equ   BIT18   ;Draw and handle the help button. It sits left of the
                                  ;  minimize button and posts SC_CONTEXTHELP, which puts the
                                  ;  application in help mode. Not part of NCF_ALL_BUTTONS: a
                                  ;  window only shows it if it really answers WM_HELP, the
                                  ;  same way the OS only shows it with WS_EX_CONTEXTHELP.
NCF_ALL_BUTTONS     equ   NCF_BTN_MINIMIZE or NCF_BTN_MAXIMIZE or NCF_BTN_CLOSE
NCF_STANDARD        equ   NCF_ENABLED or NCF_SHOW_ICON or NCF_SHOW_TEXT or NCF_ALL_BUTTONS or \
                          NCF_SIZEABLE

;Non Client internal state (Window.dNCState)
NCS_ACTIVE          equ   BIT00   ;The window is currently active
NCS_ALT_COLORS      equ   BIT01   ;The alternate color set is in use (frame flashing)
NCS_CAPTURED        equ   BIT02   ;A caption button captured the mouse
NCS_TRACKING        equ   BIT03   ;TrackMouseEvent is armed
NCS_RGN_BUSY        equ   BIT04   ;SetWindowRgn is running, reentry lock

;Caption button glyphs
NCG_MINIMIZE        equ   1
NCG_MAXIMIZE        equ   2
NCG_RESTORE         equ   3
NCG_CLOSE           equ   4
NCG_HELP            equ   5

IDT__NCFLASH_       equ   0BFFEh  ;Timer ID used by SetNCFlash
NC_FLASH_MAX_BITS   equ   32      ;A pattern is one DWORD, so 32 steps is the limit

;Flashing patterns for Window.SetNCFlash. A pattern is a binary sequence, one bit per step:
;0 selects the normal color set of the window state, 1 the alternate one. It is read from the
;left, so the sequence plays exactly as it is written down, and it starts again from its first
;bit when the last one was played. Every pattern comes with the number of bits it uses, because
;leading zeros carry information and the value alone cannot tell them from an unused register.
NCFP_BLINK          equ   10b         ;On, off. The even blinking of the previous versions.
NCFP_BLINK_BITS     equ   2
NCFP_PULSE          equ   1000b       ;One short flash, then a long rest
NCFP_PULSE_BITS     equ   4
NCFP_HEARTBEAT      equ   10100000b   ;Two quick flashes, then a rest
NCFP_HEARTBEAT_BITS equ   8
MAX_NC_TEXT         equ   128         ;Maximal caption text length

;Answer of the undocumented UAH messages (WM_NCUAHDRAWCAPTION / WM_NCUAHDRAWFRAME).
;The theme engine sends them to find out if the application draws its own non client area.
;  TRUE  = they are swallowed. The themed caption never overpaints the custom frame, but the
;          window leaves the themed non client path, and it may stay on the legacy frame after
;          the theme has been removed. Everything the OS keeps drawing in that area is then
;          rendered classically, the MENU BAR above all: its background turns from the themed
;          white into COLOR_MENUBAR and the open item from the pale themed highlight into a
;          solid COLOR_HIGHLIGHT bar. Nothing in this object can change that, the menu is
;          painted by DefWindowProc with the theme state of the window.
;  FALSE = they are forwarded to DefWindowProc. The window remains on the themed path and keeps
;          the themed menu bar, at the price of a possible short flicker of the system caption,
;          which is painted first and overpainted by UpdateNC right afterwards.
ifndef NC_SWALLOW_UAH
  NC_SWALLOW_UAH    equ   TRUE
endif

; Width of the area that returns a sizing hit code on the frame of a window with
;  NCF_KEEP_SIZE. The invisible margin of the window rectangle, which a native window is grabbed
;  on as well, is clipped away by the window region and therefore receives no mouse input. The
;  value is measured from the outer edge of the VISIBLE frame inwards.
ifndef NC_GRAB_WIDTH
  NC_GRAB_WIDTH     equ   6
endif


; One complete color set of the frame. NC_THEME holds three of them, one per window state, so
; a further state costs one structure instead of five more fields, and the painting code reads
; the set the state selects instead of repeating itself once per state.

NC_THEME_CLRSET struct
  dClrCaption1      COLORREF  ?     ;Caption background, gradient start (top)
  dClrCaption2      COLORREF  ?     ;Caption background, gradient end (bottom), NCF_GRADIENT
  dClrText          COLORREF  ?     ;Caption text
  dClrBorder        COLORREF  ?     ;Left, right, top and bottom frame
  dClrGlyph         COLORREF  ?     ;Caption button glyphs
NC_THEME_CLRSET ends
PNC_THEME_CLRSET typedef ptr NC_THEME_CLRSET

; Non Client theme. All fields are inputs, the structure is never written by the object.
; A zero metric selects the corresponding system metric.

NC_THEME struct
  dFlags            DWORD     ?     ;NCF_xxx
  ;Metrics
  dCaptionHeight    DWORD     ?     ;Height of the caption band, top border included
  dBorderWidth      DWORD     ?     ;Thickness of the left, right and bottom frame
  dBottomHeight     DWORD     ?     ;Height of the bottom band (NCF_BOTTOM_BAND)
  dButtonWidth      DWORD     ?     ;Width of a single caption button
  dIconSize         DWORD     ?     ;Width and height of the caption icon
  dPadding          DWORD     ?     ;Space between border, icon, text and buttons
  ;Color sets, one per window state
  ClrActive         NC_THEME_CLRSET {}    ;Window is active
  ClrInactive       NC_THEME_CLRSET {}    ;Window is inactive
  ClrAlternate      NC_THEME_CLRSET {}    ;Frame is flashing (see Window.SetNCFlash)
  ;Caption button feedback
  dClrBtnHot        COLORREF  ?     ;Background of the hovered button
  dClrBtnPushed     COLORREF  ?     ;Background of the pressed button
  dClrBtnCloseHot   COLORREF  ?     ;Background of the hovered close button
  dClrStripe        COLORREF  ?     ;NCF_HAZARD_STRIPES
  ;Caption font. If NULL, a font is created from the system caption font.
  hFont             HFONT     ?
NC_THEME ends
PNC_THEME typedef ptr NC_THEME

; Non Client metrics. Calculated on the fly, all coordinates are window relative.

NC_METRICS struct
  dOffsetX          DWORD   ?           ;Left inset of the visible frame
  dOffsetY          DWORD   ?                         ;TOP inset of the visible frame (was top and
                                        ;  bottom together). Zero for a restored window, the
                                        ;  caption starts at the upper edge of the rectangle.
  dOffsetB          DWORD   ?                         ;BOTTOM inset of the visible frame
  dWidth            DWORD   ?           ;Visible frame width
  dHeight           DWORD   ?           ;Visible frame height
  dCaption          DWORD   ?           ;Caption band height
  dBorder           DWORD   ?           ;Frame thickness, left, right and bottom
  dBottom           DWORD   ?           ;Bottom band height
  dButton           DWORD   ?           ;Caption button width
  dIcon             DWORD   ?           ;Caption icon size
  dPadding          DWORD   ?
  FrameRect         RECT    {}          ;Visible frame
  CaptionRect       RECT    {}          ;Area available for the caption text
  IconRect          RECT    {}
  MinRect           RECT    {}
  HelpRect          RECT    {}
  MaxRect           RECT    {}
  CloseRect         RECT    {}
NC_METRICS ends
PNC_METRICS typedef ptr NC_METRICS


; --------------------------------------------------------------------------------------------------
; Object:  Window
; Purpose: Implement a base object for windows user interface descendant objects.
;          Object pointer is stored in the window GWL_USERDATA slot.

Object Window, WindowID, WinPrimer
  RedefineMethod    Done
  VirtualMethod     InitWindow
  VirtualMethod     WndProc,            DWORD, WPARAM, LPARAM
  VirtualMethod     DefProc,            DWORD, WPARAM, LPARAM

  RedefineMethod    RecalcFrame

  ;Non Client area methods
  VirtualMethod     SetNCTheme,         PNC_THEME
  VirtualMethod     SetNCFlash,         DWORD, DWORD, DWORD
  VirtualMethod     PaintNC,            HDC
  VirtualMethod     UpdateNC

  ;Dynamic Layout messages
  VirtualEvent      OnGetMinMaxInfo,    WM_GETMINMAXINFO
  VirtualEvent      OnSize,             WM_SIZE

  ;Non Client area messages
  VirtualEvent      OnNcCalcSize,       WM_NCCALCSIZE
  VirtualEvent      OnNcPaint,          WM_NCPAINT
  VirtualEvent      OnNcActivate,       WM_NCACTIVATE
  VirtualEvent      OnNcHitTest,        WM_NCHITTEST
  VirtualEvent      OnNcLButtonDown,    WM_NCLBUTTONDOWN
  VirtualEvent      OnNcLButtonUp,      WM_NCLBUTTONUP
  VirtualEvent      OnNcMouseMove,      WM_NCMOUSEMOVE
  VirtualEvent      OnNcMouseLeave,     WM_NCMOUSELEAVE
  VirtualEvent      OnMouseMove,        WM_MOUSEMOVE
  VirtualEvent      OnLButtonUp,        WM_LBUTTONUP
  VirtualEvent      OnSetText,          WM_SETTEXT
  VirtualEvent      OnSetIcon,          WM_SETICON
  VirtualEvent      OnWindowPosChanged, WM_WINDOWPOSCHANGED
  VirtualEvent      OnUAHDrawCaption,   WM_NCUAHDRAWCAPTION
  VirtualEvent      OnUAHDrawFrame,     WM_NCUAHDRAWFRAME

  DefineVariable    pDynamicLayout,     PDL_HEADER, NULL
  DefineVariable    pNCTheme,           PNC_THEME,  NULL    ;NULL = standard OS frame
  DefineVariable    hNCFont,            HFONT,      0       ;Created on demand, released in Done
  DefineVariable    hNCGlyphFont,       HFONT,      0       ;Caption glyph font (NCF_MDL2_GLYPHS)
  DefineVariable    dNCState,           DWORD,      0       ;NCS_xxx
  DefineVariable    dNCHotItem,         DWORD,      0       ;HTxxx of the hovered caption button
  DefineVariable    dNCPushedItem,      DWORD,      0       ;HTxxx of the pressed caption button
  DefineVariable    dNCFlashPattern,    DWORD,      0       ;Binary sequence played while flashing
  DefineVariable    dNCFlashBits,       DWORD,      0       ;Bits of it in use, 0 = not flashing
  DefineVariable    dNCFlashPos,        DWORD,      0       ;Bit currently played
  DefineVariable    dNCSaveStyle,       DWORD,      0       ;GWL_STYLE before the theme was installed
  DefineVariable    dNCSaveExStyle,     DWORD,      0       ;GWL_EXSTYLE before the theme was installed
  DefineVariable    NCMargin,           RECT,       {}      ; Handed to NCCalcMetrics and NCPaintMenuBar
  DefineVariable    dNCRgnWidth,        DWORD,      0       ;Size of the window region in use
  DefineVariable    dNCRgnHeight,       DWORD,      0       ;  (NCF_SQUARE_CORNERS)
ObjectEnd


; ==================================================================================================

if IMPLEMENT

GetChildWndInfo struct
  hParent         HWND    ?
  pInfo           PChildWndInfo ?
  dChildCount     DWORD   ?
GetChildWndInfo ends
PGetChildWndInfo typedef ptr GetChildWndInfo

MoveChildWndInfo struct
  hParent         HWND    ?
  pInfo           PChildWndInfo ?
  hDWP            HANDLE  ?               ;DeferWindowPos HANDLE
  dDeltaX         DWORD   ?               ;Only positive values allowed
  dDeltaY         DWORD   ?               ;Only positive values allowed
  dResizeRequest  DWORD   ?               ;SIZE_RESTORED, SIZE_MINIMIZED, SIZE_MAXIMIZED, ...
MoveChildWndInfo ends
PMoveChildWndInfo typedef ptr MoveChildWndInfo

NCCalcMetrics proto :HWND, :PNC_THEME, :POINTER, :PNC_METRICS, :POINTER
NCFillRect    proto :HDC, :POINTER, :COLORREF


; --------------------------------------------------------------------------------------------------
; Method:    Window.OnGetMinMaxInfo
; Purpose:   Event procedure for WM_GETMINMAXINFO message.
; Arguments: Arg1: First message parameter.
;            Arg2: Second message parameter.
; Return:    eax = Zero.

Method Window.OnGetMinMaxInfo, uses xbx xsi, wParam:WPARAM, lParam:LPARAM
  local CRect:RECT, WRect:RECT

  SetObject xsi
;  DbgText "Window.OnGetMinMaxInfo"
  mov xbx, [xsi].pDynamicLayout
  .if xbx != NULL
    invoke GetWindowRect, [xsi].hWnd, addr WRect
    invoke GetClientRect, [xsi].hWnd, addr CRect
    mov xdx, lParam                                     ;xdx -> MINMAXINFO
    .ifBitSet [xbx].DL_HEADER.dFlags, DLF_LIMIT_MIN_X
      mov eax, [xbx].DL_HEADER.MinSize.x
      add eax, WRect.right
      sub eax, WRect.left
      sub eax, CRect.right
      mov [xdx].MINMAXINFO.ptMinTrackSize.x, eax
    .endif
    .ifBitSet [xbx].DL_HEADER.dFlags, DLF_LIMIT_MIN_Y
      mov eax, [xbx].DL_HEADER.MinSize.y
      add eax, WRect.bottom
      sub eax, WRect.top
      sub eax, CRect.bottom
      mov [xdx].MINMAXINFO.ptMinTrackSize.y, eax
    .endif
    .ifBitSet [xbx].DL_HEADER.dFlags, DLF_LIMIT_MAX_X
      mov eax, [xbx].DL_HEADER.MaxSize.x
      add eax, WRect.right
      sub eax, WRect.left
      sub eax, CRect.right
      mov [xdx].MINMAXINFO.ptMaxTrackSize.x, eax
    .endif
    .ifBitSet [xbx].DL_HEADER.dFlags, DLF_LIMIT_MAX_Y
      mov eax, [xbx].DL_HEADER.MaxSize.y
      add eax, WRect.bottom
      sub eax, WRect.top
      sub eax, CRect.bottom
      mov [xdx].MINMAXINFO.ptMaxTrackSize.y, eax
    .endif
  .endif
  xor eax, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.InitWindow
; Purpose:    Gatter children data and initialize internal structures.
; Return:     eax = Child count.

GetChildInfo proc uses xbx xsi hWnd:HWND, pGetChildWndInfo:PGetChildWndInfo
  mov xbx, pGetChildWndInfo
  invoke GetMenu, hWnd                                  ;eax = Control ID
  .if eax == IDC__GRIPPER_
    inc [xbx].GetChildWndInfo.dChildCount               ;Include the Gripper in the count
  .else
    mov xsi, [xbx].GetChildWndInfo.pInfo
    invoke GetParent, hWnd
    .if xax == [xbx].GetChildWndInfo.hParent
      invoke GetWindowRect, hWnd, addr [xsi].DL_CHILD_INFO.PositionInfo
      ;Convert to width and height values.
      mov eax, [xsi].DL_CHILD_INFO.PositionInfo.right
      mov ecx, [xsi].DL_CHILD_INFO.PositionInfo.bottom
      sub eax, [xsi].DL_CHILD_INFO.PositionInfo.left
      sub ecx, [xsi].DL_CHILD_INFO.PositionInfo.top
      mov [xsi].DL_CHILD_INFO.PositionInfo.right, eax
      mov [xsi].DL_CHILD_INFO.PositionInfo.bottom, ecx
      ;Convert to x/y coordinates relative to the parent.
      invoke ScreenToClient, [xbx].GetChildWndInfo.hParent, addr [xsi].DL_CHILD_INFO.PositionInfo.left
      ;Move to the next DL_CHILD_INFO.
      mov xcx, sizeof(DL_CHILD_INFO)
      add [xbx].GetChildWndInfo.pInfo, xcx
      inc [xbx].GetChildWndInfo.dChildCount             ;Include the Gripper in the count
    .endif
  .endif
  mov eax, TRUE                                         ;Continue enumeration
  ret
GetChildInfo endp

NCGetFrameMargins proto :HWND, :POINTER                 ; , implemented further down

Method Window.InitWindow, uses xbx xsi
  local CRect:RECT, GCWI:GetChildWndInfo, Gripper:RECT, Margins:RECT

;  DbgText "Window.OnInitWindow"
  SetObject xsi

  ;If a non client theme was assigned before the window was created, apply it now.
  .if [xsi].pNCTheme != NULL
    ; A theme installed before the window existed could not measure the frame margins.
    ; They are the inset of the visible frame, so they are measured here, while the
    ; window still carries the standard frame.
    mov xax, [xsi].pNCTheme
    .ifBitSet [xax].NC_THEME.dFlags, NCF_KEEP_SIZE
      mov eax, [xsi].NCMargin.left
      or eax, [xsi].NCMargin.top
      or eax, [xsi].NCMargin.right
      or eax, [xsi].NCMargin.bottom
      .if eax == 0
        invoke NCGetFrameMargins, [xsi].hWnd, addr Margins
        m2m [xsi].NCMargin.left, Margins.left, eax
        m2m [xsi].NCMargin.top, Margins.top, eax
        m2m [xsi].NCMargin.right, Margins.right, eax
        m2m [xsi].NCMargin.bottom, Margins.bottom, eax
      .endif
    .endif
    invoke GetActiveWindow
    .if xax == [xsi].hWnd
      or [xsi].dNCState, NCS_ACTIVE
    .endif
    OCall xsi.RecalcFrame
  .endif

  mov xbx, [xsi].pDynamicLayout
  .if xbx != NULL

    ;Get the initial dialog size to use it as a reference to calculate the size changes.
    invoke GetClientRect, [xsi].hWnd, addr CRect
    mrm [xbx].DL_HEADER.IniSize.x, CRect.right, eax
    mrm [xbx].DL_HEADER.IniSize.y, CRect.bottom, ecx
    .ifBitSet [xbx].DL_HEADER.dFlags, DLF_LOAD_MIN_X
      mov [xbx].DL_HEADER.MinSize.x, eax
    .endif
    .ifBitSet [xbx].DL_HEADER.dFlags, DLF_LOAD_MIN_Y
      mov [xbx].DL_HEADER.MinSize.y, ecx
    .endif
    .ifBitSet [xbx].DL_HEADER.dFlags, DLF_LOAD_MAX_X
      mov [xbx].DL_HEADER.MaxSize.x, eax
    .endif
    .ifBitSet [xbx].DL_HEADER.dFlags, DLF_LOAD_MAX_Y
      mov [xbx].DL_HEADER.MaxSize.y, ecx
    .endif

    .ifBitSet [xbx].DL_HEADER.dFlags, DLF_ADD_GRIPPER
      ;Calculate Gripper position and size
      invoke GetSystemMetrics, SM_CXVSCROLL
      mov ecx, CRect.right
      sub ecx, eax
      inc ecx
      mov edx, CRect.bottom
      sub edx, eax
      mov Gripper.left, ecx
      mov Gripper.top, edx
      mov Gripper.right, eax
      mov Gripper.bottom, eax
      ;Create the gripper
      invoke CreateWindowEx, 0, $OfsCStr("ScrollBar"), NULL, \
                             WS_CHILD or WS_VISIBLE or SBS_HORZ or SBS_SIZEGRIP, \
                             Gripper.left, Gripper.top, Gripper.right, Gripper.bottom, \
                             [xsi].hWnd, IDC__GRIPPER_, hInstance, 0
    .endif
    m2m GCWI.hParent, [xsi].hWnd, xcx
    lea xax, [xbx + sizeof(DL_HEADER)]                    ;xax -> first DL_CHILD_INFO structure
    mov GCWI.pInfo, xax
    m2z GCWI.dChildCount

    invoke EnumChildWindows, [xsi].hWnd, offset(GetChildInfo), addr GCWI

    m2m [xbx].DL_HEADER.dChildCount, GCWI.dChildCount, eax
  .else
    xor eax, eax
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnSize
; Purpose:    Event procedure for WM_SIZE message.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter.
; Return:     eax = Zero if handled.

MoveChildWnd proc uses xbx xsi hWnd:HWND, pMoveChildWndInfo:PMoveChildWndInfo
  local WRect:RECT, CRect:RECT

  mov xbx, pMoveChildWndInfo
  mov xsi, [xbx].MoveChildWndInfo.pInfo
  invoke GetMenu, hWnd
  .if eax == IDC__GRIPPER_
    .if [xbx].MoveChildWndInfo.dResizeRequest == SIZE_MAXIMIZED
      invoke ShowWindow, hWnd, SW_HIDE
    .else
      invoke ShowWindow, hWnd, SW_SHOW
      invoke GetClientRect, [xbx].MoveChildWndInfo.hParent, addr WRect
      invoke GetClientRect, hWnd, addr CRect
      mov eax, CRect.right
      dec eax
      sub WRect.right, eax
      mov eax, CRect.bottom
      sub WRect.bottom, eax
      invoke DeferWindowPos, [xbx].MoveChildWndInfo.hDWP, hWnd, 0, \
                             WRect.right, WRect.bottom, 0, 0, \
                             SWP_NOOWNERZORDER or SWP_NOZORDER or SWP_NOSIZE
      ;In case Windows had to allocate a new memory block, update the DeferWindowPos HANDLE.
      mov [xbx].MoveChildWndInfo.hDWP, xax
    .endif
  .else
    invoke GetParent, hWnd
    .if xax == [xbx].MoveChildWndInfo.hParent
      ;Calculate the new child window position according to the passed parameters.
      invoke MulDiv, [xbx].MoveChildWndInfo.dDeltaX, [xsi].DL_CHILD_INFO.ChangeInfo.left, 100
      add eax, [xsi].DL_CHILD_INFO.PositionInfo.left
      mov WRect.left, eax

      invoke MulDiv, [xbx].MoveChildWndInfo.dDeltaY, [xsi].DL_CHILD_INFO.ChangeInfo.top, 100
      add eax, [xsi].DL_CHILD_INFO.PositionInfo.top
      mov WRect.top, eax

      invoke MulDiv, [xbx].MoveChildWndInfo.dDeltaX, [xsi].DL_CHILD_INFO.ChangeInfo.right, 100
      add eax, [xsi].DL_CHILD_INFO.PositionInfo.right
      mov WRect.right, eax

      invoke MulDiv, [xbx].MoveChildWndInfo.dDeltaY, [xsi].DL_CHILD_INFO.ChangeInfo.bottom, 100
      add eax, [xsi].DL_CHILD_INFO.PositionInfo.bottom
      mov WRect.bottom, eax

      invoke DeferWindowPos, [xbx].MoveChildWndInfo.hDWP, hWnd, 0, \
                             WRect.left, WRect.top, WRect.right, WRect.bottom, \
                             SWP_NOOWNERZORDER or SWP_NOZORDER
      ;In case Windows had to allocate a new memory block, update the DeferWindowPos HANDLE.
      mov [xbx].MoveChildWndInfo.hDWP, xax

      ;Move to next DL_CHILD_INFO.
      mov xcx, sizeof(DL_CHILD_INFO)
      add [xbx].MoveChildWndInfo.pInfo, xcx
    .endif
  .endif
  mov eax, TRUE                                         ;Continue enumeration
  ret
MoveChildWnd endp

Method Window.OnSize, uses xsi, wParam:WPARAM, lParam:LPARAM
  local MCWI:MoveChildWndInfo

;  DbgText "Window.OnSize"
  SetObject xsi
  .if wParam != SIZE_MINIMIZED
    mov xdx, [xsi].pDynamicLayout
    .if xdx != NULL
      mov xcx, lParam
      movsx eax, cx                                       ;eax = new client x size
      sub eax, [xdx].DL_HEADER.IniSize.x
      mov MCWI.dDeltaX, eax
      shr ecx, 16
      movsx eax, cx                                       ;eax = new client y size
      sub eax, [xdx].DL_HEADER.IniSize.y
      mov MCWI.dDeltaY, eax

      lea xax, [xdx + sizeof(DL_HEADER)]                  ;xax -> first DL_CHILD_INFO structure
      mov MCWI.pInfo, xax

      mov MCWI.hDWP, $invoke(BeginDeferWindowPos, [xdx].DL_HEADER.dChildCount)
      mrm MCWI.hParent, [xsi].hWnd, xcx
      m2m MCWI.dResizeRequest, DWORD ptr wParam, eax
      invoke EnumChildWindows, xcx, offset(MoveChildWnd), addr MCWI
      invoke EndDeferWindowPos, MCWI.hDWP
    .endif
  .endif

  ;The caption width changed => repaint the frame.
  .if [xsi].pNCTheme != NULL
    OCall xsi.UpdateNC
  .endif

  xor eax, eax
MethodEnd


; ==================================================================================================
; Non Client area support
; ==================================================================================================

; --------------------------------------------------------------------------------------------------
; Procedure:  NCDlgReturn
; Purpose:    Translate the result of a non client event into what a DIALOG procedure has to
;             return. Objects whose procedure is a window procedure don't need it.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: Message ID.
;             Arg3: Result the event returned.
; Return:     xax = Value the dialog procedure has to return.
; Note:       A dialog procedure returns a BOOL, not the result of the message: TRUE means
;             "handled", FALSE means "do the default processing", and the real result has to be
;             left in DWLP_MSGRESULT. The non client events return genuine results instead,
;             among them zero, and zero is what a dialog manager reads as "not handled".
;             It then runs the default processing a second time, on the same data:
;               WM_NCCALCSIZE  subtracts the frame twice. The client area ends up one caption
;                              and one border too small and the dialog content is cut off at
;                              the bottom. This happens with no theme installed as well, since
;                              the event answers the message in either case.
;               WM_NCHITTEST   the event returns a hit code, which is not zero, so the dialog
;                              manager takes the message as handled and returns DWLP_MSGRESULT
;                              instead, normally zero. HTNOWHERE makes the whole window deaf.
;               WM_NCPAINT     the standard frame is painted over the custom one.
;             The messages listed below are the ones the object always answers itself.

NCDlgReturn proc hDlg:HWND, uMsg:DWORD, xResult:XWORD
  mov eax, uMsg
  .if eax == WM_NCCALCSIZE || eax == WM_NCPAINT || eax == WM_NCACTIVATE || \
      eax == WM_NCHITTEST || eax == WM_NCLBUTTONDOWN || eax == WM_NCLBUTTONUP || \
      eax == WM_NCMOUSEMOVE || eax == WM_NCMOUSELEAVE || eax == WM_SETTEXT || \
      eax == WM_SETICON || eax == WM_WINDOWPOSCHANGED || eax == WM_THEMECHANGED || \
      eax == WM_NCUAHDRAWCAPTION || eax == WM_NCUAHDRAWFRAME
    invoke SetWindowLongPtr, hDlg, DWLP_MSGRESULT, xResult
    mov xax, TRUE                                       ;Handled, don't process it again
  .else
    mov xax, xResult
  .endif
  ret
NCDlgReturn endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCIsEnabled
; Purpose:    Check if the custom non client rendering is active.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: -> NC_THEME structure or NULL.
; Return:     eax = TRUE if the custom rendering must be used, otherwise FALSE.
; Note:       A MAXIMIZED CHILD window is excluded, which is the state of a maximized MDI child.
;             Such a window has no visible non client area at all: the OS enlarges its window
;             rectangle by exactly the frame and caption it computes from the SYSTEM metrics, so
;             that both come to lie outside the visible part of the MDI client, and moves icon
;             and caption buttons into the menu bar of the frame window. Reporting another
;             caption height in WM_NCCALCSIZE would shift the client area of the child against
;             the area the MDI client shows, and painting a caption that nobody can see is
;             wasted work. The frame has to stay exactly what the default procedure makes of it.

NC_MDI_HIDDEN     equ   WS_CHILD or WS_MAXIMIZE

NCIsEnabled proc hWnd:HWND, pTheme:PNC_THEME
  mov xax, pTheme
  .if xax != NULL
    .ifBitSet [xax].NC_THEME.dFlags, NCF_ENABLED
      invoke GetWindowLongPtr, hWnd, GWL_STYLE
      and eax, NC_MDI_HIDDEN
      .if eax != NC_MDI_HIDDEN
        mov eax, TRUE
        ret
      .endif
    .endif
  .endif
  xor eax, eax
  ret
NCIsEnabled endp

; --------------------------------------------------------------------------------------------------
; Dynamic access to uxtheme.dll and dwmapi.dll
; Note:       These declarations are shared by NCGetFrameMargins, NCSetCornerPreference and
;             NCRestoreSystemFrame.
;             While the object paints its own frame, the UAH messages (WM_NCUAHDRAWCAPTION and
;             WM_NCUAHDRAWFRAME) are swallowed and WM_NCACTIVATE / WM_NCPAINT never reach
;             DefWindowProc. The theme engine takes the window out of the themed non client path
;             and it never comes back by itself: the window keeps the legacy frame that
;             DefWindowProc draws (grey gradient caption, 3D border, classic buttons), although
;             all window styles are still correct.
;             SetWindowTheme(hWnd, NULL, NULL) puts the window back on the default window theme,
;             DWMWA_NCRENDERING_POLICY re-enables the frame composition of the DWM.
;             Both functions are called dynamically, so neither uxtheme.lib nor dwmapi.lib has to
;             be linked to the project.

DWMWA_NCRENDERING_POLICY    equ   2
DWMNCRP_USEWINDOWSTYLE      equ   0

NCSetWindowThemeProc  typedef proto :HWND, :POINTER, :POINTER
PNCSetWindowThemeProc typedef ptr NCSetWindowThemeProc
NCDwmSetAttributeProc typedef proto :HWND, :DWORD, :POINTER, :DWORD
PNCDwmSetAttributeProc typedef ptr NCDwmSetAttributeProc
ifndef PNCDwmGetAttributeProc
  NCDwmGetAttributeProc typedef proto :HWND, :DWORD, :POINTER, :DWORD
  PNCDwmGetAttributeProc typedef ptr NCDwmGetAttributeProc
endif

;GetProcAddress always expects an ANSI string, also in a UNICODE build. $OfsCStr would deliver a
;WIDE string there and the lookup would silently fail.
.data
szNCSetWindowTheme        db "SetWindowTheme", 0
szNCDwmSetWindowAttribute db "DwmSetWindowAttribute", 0
.code

; --------------------------------------------------------------------------------------------------
; Procedure:  NCGetFrameMargins
; Purpose:    Measure the invisible part of the window frame.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: -> RECT structure receiving the 4 margins (left, top, right, bottom).
; Return:     Nothing.
; Note:       The window rectangle of a standard window is bigger than what the user sees: the
;             resizing border on the left, right and bottom side is invisible, the DWM doesn't
;             paint it. A window that paints its own frame paints the complete window rectangle,
;             so these pixels become visible and the window looks bigger than before, although
;             its rectangle didn't change at all.
;             DWMWA_EXTENDED_FRAME_BOUNDS delivers the visible rectangle. The difference to the
;             window rectangle is the invisible margin. Measure it BEFORE the frame is taken over,
;             because afterwards the DWM reports the complete window rectangle.
;             If the DWM cannot be queried, the margins are estimated from the system metrics.

DWMWA_EXTENDED_FRAME_BOUNDS equ   9
DWMWA_WINDOW_CORNER_PREFERENCE equ 33
DWMWCP_DEFAULT              equ   0
DWMWCP_DONOTROUND           equ   1

.data
szNCDwmGetWindowAttr      db "DwmGetWindowAttribute", 0
.code

NCGetFrameMargins proc uses xbx xdi hWnd:HWND, pMargins:POINTER
  local WRect:RECT, FBounds:RECT, pDwmGetAttribute:PNCDwmGetAttributeProc
  local dPadded:DWORD, bDone:DWORD

  mov xdi, pMargins
  m2z bDone

  ;--- A child window has no DWM frame -----------------------------------------------------------
  ;Its window rectangle is completely visible, there is no invisible resizing border around it,
  ;so all four margins are zero. The DWM reports the window rectangle itself for such a window,
  ;which fails the plausibility check below, and the estimation from the system metrics would
  ;then invent a margin that does not exist.
  invoke GetWindowLongPtr, hWnd, GWL_STYLE
  and eax, WS_CHILD
  .if eax != 0
    m2z [xdi].RECT.left
    m2z [xdi].RECT.top
    m2z [xdi].RECT.right
    m2z [xdi].RECT.bottom
    ret
  .endif

  invoke GetWindowRect, hWnd, addr WRect

  ;--- Ask the DWM for the visible frame bounds --------------------------------------------------
  ;Only of a window that is already visible. For a window that was never shown the DWM has
  ;nothing composed yet and reports the window rectangle itself, which yields margins of zero:
  ;NCF_KEEP_SIZE would then silently do nothing.
  invoke IsWindowVisible, hWnd
  .if eax == FALSE
    jmp @@Estimate
  .endif
  invoke GetModuleHandle, $OfsCStr("dwmapi.dll")
  .if xax == NULL
    invoke LoadLibrary, $OfsCStr("dwmapi.dll")
  .endif
  .if xax != NULL
    invoke GetProcAddress, xax, addr szNCDwmGetWindowAttr
    .if xax != NULL
      mov pDwmGetAttribute, xax
      invoke pDwmGetAttribute, hWnd, DWMWA_EXTENDED_FRAME_BOUNDS, addr FBounds, sizeof(RECT)
      .if eax == S_OK
        mov eax, FBounds.left
        sub eax, WRect.left
        mov [xdi].RECT.left, eax
        mov ecx, eax
        mov eax, FBounds.top
        sub eax, WRect.top
        mov [xdi].RECT.top, eax
        or ecx, eax
        mov eax, WRect.right
        sub eax, FBounds.right
        mov [xdi].RECT.right, eax
        or ecx, eax
        mov eax, WRect.bottom
        sub eax, FBounds.bottom
        mov [xdi].RECT.bottom, eax
        or ecx, eax
        ;Plausibility check: no negative and no absurd value. All four zero is implausible
        ;too, a framed window always has an invisible resizing border.
        .if sdword ptr ecx >= 0 && ecx != 0
          .if [xdi].RECT.left < 32 && [xdi].RECT.top < 32 && \
              [xdi].RECT.right < 32 && [xdi].RECT.bottom < 32
            mov bDone, TRUE
          .endif
        .endif
      .endif
    .endif
  .endif

  ;--- Estimation from the system metrics --------------------------------------------------------
@@Estimate:
  .if bDone == FALSE
    invoke GetSystemMetrics, SM_CXPADDEDBORDER
    mov dPadded, eax
    invoke GetSystemMetrics, SM_CXSIZEFRAME
    add eax, dPadded
    dec eax                                             ;1 pixel of the frame stays visible
    .if sdword ptr eax < 0
      xor eax, eax
    .endif
    mov [xdi].RECT.left, eax
    mov [xdi].RECT.right, eax
    mov [xdi].RECT.bottom, eax
    m2z [xdi].RECT.top                                  ;The caption starts at the window top
  .endif
  ret
NCGetFrameMargins endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCSetCornerPreference
; Purpose:    Set the corner rounding of a window (Windows 11 and higher).
; Arguments:  Arg1: Window HANDLE.
;             Arg2: DWMWCP_xxx value.
; Return:     Nothing.
; Note:       The call fails silently on older systems, where the attribute doesn't exist.

NCSetCornerPreference proc uses xbx hWnd:HWND, dPreference:DWORD
  local pDwmSetAttribute:PNCDwmSetAttributeProc, dValue:DWORD

  invoke GetModuleHandle, $OfsCStr("dwmapi.dll")
  .if xax == NULL
    invoke LoadLibrary, $OfsCStr("dwmapi.dll")
  .endif
  .if xax != NULL
    invoke GetProcAddress, xax, addr szNCDwmSetWindowAttribute
    .if xax != NULL
      mov pDwmSetAttribute, xax
      m2m dValue, dPreference, eax
      invoke pDwmSetAttribute, hWnd, DWMWA_WINDOW_CORNER_PREFERENCE, addr dValue, sizeof(DWORD)
    .endif
  .endif
  ret
NCSetCornerPreference endp


; --------------------------------------------------------------------------------------------------
; Procedure:  NCRestoreSystemFrame
; Purpose:    Put the window back on the themed (DWM) rendering of the non client area.
; Arguments:  Arg1: Window HANDLE.
; Return:     Nothing.

NCRestoreSystemFrame proc uses xbx hWnd:HWND
  local pSetWindowTheme:PNCSetWindowThemeProc, pDwmSetAttribute:PNCDwmSetAttributeProc
  local dPolicy:DWORD

  ;--- uxtheme.dll: back to the default window theme --------------------------------------------
  invoke GetModuleHandle, $OfsCStr("uxtheme.dll")
  .if xax == NULL
    invoke LoadLibrary, $OfsCStr("uxtheme.dll")
  .endif
  .if xax != NULL
    invoke GetProcAddress, xax, addr szNCSetWindowTheme
    .if xax != NULL
      mov pSetWindowTheme, xax
      invoke pSetWindowTheme, hWnd, NULL, NULL
    .endif
  .endif

  ;--- dwmapi.dll: re-enable the non client rendering --------------------------------------------
  invoke GetModuleHandle, $OfsCStr("dwmapi.dll")
  .if xax == NULL
    invoke LoadLibrary, $OfsCStr("dwmapi.dll")
  .endif
  .if xax != NULL
    invoke GetProcAddress, xax, addr szNCDwmSetWindowAttribute
    .if xax != NULL
      mov pDwmSetAttribute, xax
      ;DWMNCRP_USEWINDOWSTYLE lets the window style decide. If that is not enough, use
      ;DWMNCRP_ENABLED to switch the non client rendering on unconditionally.
      mov dPolicy, DWMNCRP_USEWINDOWSTYLE
      invoke pDwmSetAttribute, hWnd, DWMWA_NCRENDERING_POLICY, addr dPolicy, sizeof(DWORD)
    .endif
  .endif
  ret
NCRestoreSystemFrame endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCGetStdInsets
; Purpose:    Deliver the insets that DefWindowProc applies to the window rectangle for the frame
;             and the caption, without the menu bar.
; Arguments:  Arg1: -> DWORD receiving the top inset (vertical frame + caption).
;             Arg2: -> DWORD receiving the left and right inset (horizontal frame).
;             Arg3: -> DWORD receiving the bottom inset (vertical frame).  ;
; Return:     Nothing.
; Note:       ; the horizontal and the vertical frame metric are NOT the same value.
;             DefWindowProc insets left and right by SM_CXSIZEFRAME + SM_CXPADDEDBORDER and top
;             and bottom by SM_CYSIZEFRAME + SM_CXPADDEDBORDER. Correcting the bottom with the
;             horizontal inset was only invisible because both metrics are equal in the standard
;             visual styles.

NCGetStdInsets proc pTop:POINTER, pSide:POINTER, pBottom:POINTER
  local dPadded:DWORD, dFrameY:DWORD

  invoke GetSystemMetrics, SM_CXPADDEDBORDER
  mov dPadded, eax
  invoke GetSystemMetrics, SM_CXSIZEFRAME
  add eax, dPadded
  mov xcx, pSide
  mov [xcx], eax
  invoke GetSystemMetrics, SM_CYSIZEFRAME
  add eax, dPadded
  mov dFrameY, eax
  mov xcx, pBottom
  mov [xcx], eax
  invoke GetSystemMetrics, SM_CYCAPTION
  add eax, dFrameY
  mov xcx, pTop
  mov [xcx], eax
  ret
NCGetStdInsets endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCMenuBarColor
; Purpose:    Deliver the background color of the menu bar of a window.
; Arguments:  Arg1: Window HANDLE.
; Return:     eax = COLORREF.
; Note:       The background brush of the menu (MENUINFO.hbrBack) is what the OS fills the menu bar
;             with, so it is used if it is a solid brush. Otherwise the system color the OS uses:
;             COLOR_MENUBAR with flat menus, COLOR_MENU without.
;             The color was once read out of the band with GetPixel. That fails as soon as the
;             pixel belongs to something else: while an MDI child is maximized, the right end of
;             the band holds its caption buttons, and the area behind them is not painted by the
;             OS, so the sample was black and every strip around the band was filled black.

NCMenuBarColor proc uses xbx hWnd:HWND
  local MI:MENUINFO, LB:LOGBRUSH, dFlat:DWORD

  invoke GetMenu, hWnd
  .if xax != NULL
    mov xbx, xax
    mov MI.cbSize, sizeof(MENUINFO)
    mov MI.fMask, MIM_BACKGROUND
    invoke GetMenuInfo, xbx, addr MI
    .if eax != FALSE && MI.hbrBack != NULL
      invoke GetObject, MI.hbrBack, sizeof(LOGBRUSH), addr LB
      .if eax != 0 && LB.lbStyle == BS_SOLID
        mov eax, LB.lbColor
        ret
      .endif
    .endif
  .endif
  m2z dFlat
  invoke SystemParametersInfo, SPI_GETFLATMENU, 0, addr dFlat, 0
  .if dFlat != FALSE
    invoke GetSysColor, COLOR_MENUBAR
  .else
    invoke GetSysColor, COLOR_MENU
  .endif
  ret
NCMenuBarColor endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCPaintMdiButtons
; Purpose:    Repaint the caption buttons of a maximized MDI child in the menu bar of its frame.
; Arguments:  Arg1: Frame window HANDLE.
;             Arg2: Background color of the menu bar.
;             Arg3: Right limit of the band in screen coordinates (inner edge of the frame).
; Return:     Nothing.
; Note:       The band between the last button and its right end is left black by the OS as
;             well, it is filled up to Arg3.
;             While an MDI child is maximized, the OS inserts its minimize, restore and close
;             buttons as bitmap items (HBMMENU_MBAR_xxx) at the right end of the frame menu. When
;             the frame paints its own non client area, the OS draws these items with the legacy
;             renderer and leaves the margin around each button black. Filling the band before
;             does not help, the black is painted over it. The items are therefore painted again
;             after the OS: background over the whole item, button centered in it with the size
;             the legacy renderer uses (SM_CXMENUSIZE - 2) x (SM_CYMENUSIZE - 4).
;             The OS can still draw such an item on its own, while the menu is tracked or a button
;             is pressed. The black margin can then reappear until the next WM_NCPAINT.

NCPaintMdiButtons proc uses xbx xdi hWnd:HWND, dColor:COLORREF, sdClipRight:SDWORD
  local MBI:MENUBARINFO, MII:MENUITEMINFO, WRect:RECT, Rect:RECT, BtnRect:RECT
  local hMenu:HMENU, hDC:HDC, dCount:DWORD, dState:DWORD, dBtnWidth:DWORD, dBtnHeight:DWORD
  local sdLastRight:SDWORD, sdLastTop:SDWORD, sdLastBottom:SDWORD, bButton:DWORD

  invoke GetMenu, hWnd
  .if xax == NULL
    ret
  .endif
  mov hMenu, xax
  invoke GetMenuItemCount, hMenu
  .if sdword ptr eax <= 0
    ret
  .endif
  mov dCount, eax
  invoke GetSystemMetrics, SM_CXMENUSIZE
  sub eax, 2
  mov dBtnWidth, eax
  invoke GetSystemMetrics, SM_CYMENUSIZE
  sub eax, 4
  mov dBtnHeight, eax
  invoke GetWindowRect, hWnd, addr WRect
  invoke GetWindowDC, hWnd
  .if xax == NULL
    ret
  .endif
  mov hDC, xax
  m2z sdLastRight                                       ;No button found yet

  xor ebx, ebx                                          ;Item position
  .while ebx < dCount
    mov MII.cbSize, sizeof(MENUITEMINFO)
    mov MII.fMask, MIIM_BITMAP
    m2z MII.hbmpItem
    invoke GetMenuItemInfo, hMenu, ebx, TRUE, addr MII
    ;DFCS_CAPTIONCLOSE is zero, so dState cannot tell whether a button was found.
    m2z dState
    m2z bButton
    .if eax != FALSE
      mov bButton, TRUE
      mov xax, MII.hbmpItem
      .if xax == HBMMENU_MBAR_RESTORE
        mov dState, DFCS_CAPTIONRESTORE
      .elseif xax == HBMMENU_MBAR_MINIMIZE
        mov dState, DFCS_CAPTIONMIN
      .elseif xax == HBMMENU_MBAR_MINIMIZE_D
        mov dState, DFCS_CAPTIONMIN or DFCS_INACTIVE
      .elseif xax == HBMMENU_MBAR_CLOSE
        mov dState, DFCS_CAPTIONCLOSE
      .elseif xax == HBMMENU_MBAR_CLOSE_D
        mov dState, DFCS_CAPTIONCLOSE or DFCS_INACTIVE
      .else
        m2z bButton
      .endif
    .endif
    .if bButton != FALSE
      mov MBI.cbSize, sizeof(MENUBARINFO)
      mov edi, ebx
      inc edi                                           ;GetMenuBarInfo counts items from 1
      invoke GetMenuBarInfo, hWnd, OBJID_MENU, edi, addr MBI
      .if eax != FALSE
        ;Item rectangle, screen -> window relative
        mov eax, MBI.rcBar.left
        sub eax, WRect.left
        mov Rect.left, eax
        mov eax, MBI.rcBar.right
        sub eax, WRect.left
        mov Rect.right, eax
        mov eax, MBI.rcBar.top
        sub eax, WRect.top
        mov Rect.top, eax
        mov eax, MBI.rcBar.bottom
        sub eax, WRect.top
        mov Rect.bottom, eax
        invoke NCFillRect, hDC, addr Rect, dColor
        mov eax, Rect.right
        .if sdword ptr eax > sdLastRight
          mov sdLastRight, eax                          ;Right end of the rightmost button item
          m2m sdLastTop, Rect.top, ecx
          m2m sdLastBottom, Rect.bottom, ecx
        .endif
        ;Button centered in the item
        mov eax, Rect.right
        sub eax, Rect.left
        sub eax, dBtnWidth
        sar eax, 1
        add eax, Rect.left
        mov BtnRect.left, eax
        add eax, dBtnWidth
        mov BtnRect.right, eax
        mov eax, Rect.bottom
        sub eax, Rect.top
        sub eax, dBtnHeight
        sar eax, 1
        add eax, Rect.top
        mov BtnRect.top, eax
        add eax, dBtnHeight
        mov BtnRect.bottom, eax
        invoke DrawFrameControl, hDC, addr BtnRect, DFC_CAPTION, dState
      .endif
    .endif
    inc ebx
  .endw

  ;--- Rest of the band right of the last button ---------------------------------------------
  .if sdLastRight != 0
    mov eax, sdLastRight
    mov Rect.left, eax
    mov eax, sdClipRight
    sub eax, WRect.left                                 ;Screen -> window relative
    mov Rect.right, eax
    m2m Rect.top, sdLastTop, ecx
    m2m Rect.bottom, sdLastBottom, ecx
    mov eax, Rect.left
    .if sdword ptr Rect.right > eax
      invoke NCFillRect, hDC, addr Rect, dColor
    .endif
  .endif

  invoke ReleaseDC, hWnd, hDC
  ret
NCPaintMdiButtons endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCPaintMenuBar
; Purpose:    Let DefWindowProc repaint the menu bar, and nothing else.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: -> NC_THEME structure.                      ;
; Return:     Nothing.
; Note:       wParam of WM_NCPAINT is the region that has to be updated, DefWindowProc clips its
;             drawing to it. Passing a region that covers the menu bar only keeps the OS away
;             from the rest of the frame. Without this restriction DefWindowProc paints its own
;             frame band, which is SM_CXSIZEFRAME + SM_CXPADDEDBORDER wide. Everything of that
;             band that the theme border doesn't cover stays visible as a grey strip between the
;             custom border and the client area.
;             ; rcBar alone is not enough. DefWindowProc places the band dStdSide
;             pixels inside the WINDOW rectangle, and the window rectangle of a MAXIMIZED window
;             is inflated by exactly that amount. The band is then dBorder pixels wider than the
;             inner frame on both sides and the OS paints it over the custom left and right
;             border, which a restored window doesn't show. The region is therefore intersected
;             with the inner frame rectangle.

ifndef OBJID_MENU
  OBJID_MENU        equ   0FFFFFFFDh
endif

; NCCalcMetrics is implemented further down in this file, it needs a forward
;           declaration to be called from here.

NCPaintMenuBar proc uses xbx hWnd:HWND, pTheme:PNC_THEME, pInsets:POINTER
  local MBI:MENUBARINFO, NCM:NC_METRICS, WRect:RECT, Rect:RECT, FRect:RECT, dColor:COLORREF

  ;A child window never carries a menu bar and the return value of GetMenu is undefined for it,
  ;the slot holds the child identifier. Asking at all has to be avoided.
  invoke GetWindowLongPtr, hWnd, GWL_STYLE
  and eax, WS_CHILD
  .if eax != 0
    ret
  .endif
  invoke GetMenu, hWnd
  .if xax == NULL
    ret                                                 ;No menu, nothing to paint
  .endif
  mov MBI.cbSize, sizeof(MENUBARINFO)
  invoke GetMenuBarInfo, hWnd, OBJID_MENU, 0, addr MBI
  .if eax != FALSE
    ;--- Clip the band to the inner frame ------------------------------- ;
    m2m Rect.top, MBI.rcBar.top, eax
    m2m Rect.bottom, MBI.rcBar.bottom, eax
    m2m Rect.left, MBI.rcBar.left, eax
    m2m Rect.right, MBI.rcBar.right, eax
    .if pTheme != NULL
      invoke GetWindowRect, hWnd, addr WRect            ;NCCalcMetrics accepts any origin
      invoke NCCalcMetrics, hWnd, pTheme, addr WRect, addr NCM, pInsets
      ;Inner frame in screen coordinates
      mov eax, WRect.left
      add eax, NCM.FrameRect.left
      add eax, NCM.dBorder
      .if sdword ptr eax > Rect.left
        mov Rect.left, eax
      .endif
      mov eax, WRect.left
      add eax, NCM.FrameRect.right
      sub eax, NCM.dBorder
      .if sdword ptr eax < Rect.right
        mov Rect.right, eax
      .endif
    .endif
    mov eax, Rect.left
    .if sdword ptr eax < Rect.right
      ;--- Background of the band ------------------------------------------------------------
      ;The OS does not paint every pixel of the band. Behind the caption buttons of a maximized
      ;MDI child, which it inserts as right aligned bitmap items, nothing is painted and the
      ;pixels stay black. The band is therefore filled with its background color first, the
      ;OS paints the items over it.
      invoke NCMenuBarColor, hWnd
      mov dColor, eax
      invoke GetWindowDC, hWnd
      .if xax != NULL
        mov xbx, xax
        invoke GetWindowRect, hWnd, addr WRect
        mov eax, Rect.left                              ;Screen -> window relative
        sub eax, WRect.left
        mov FRect.left, eax
        mov eax, Rect.right
        sub eax, WRect.left
        mov FRect.right, eax
        mov eax, Rect.top
        sub eax, WRect.top
        mov FRect.top, eax
        mov eax, Rect.bottom
        sub eax, WRect.top
        mov FRect.bottom, eax
        invoke NCFillRect, xbx, addr FRect, dColor
        invoke ReleaseDC, hWnd, xbx
      .endif
      invoke CreateRectRgnIndirect, addr Rect           ;Screen coords, as WM_NCPAINT expects
      .if xax != NULL
        mov xbx, xax
        invoke DefWindowProc, hWnd, WM_NCPAINT, xbx, 0
        invoke DeleteObject, xbx                        ;Our region, so we delete it
        invoke NCPaintMdiButtons, hWnd, dColor, Rect.right ;Buttons of a maximized MDI child
      .endif
    .endif
  .endif
  ret
NCPaintMenuBar endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCFillRect
; Purpose:    Fill a rectangle with a solid color using the stock DC brush.
; Arguments:  Arg1: Device context HANDLE.
;             Arg2: -> RECT structure.
;             Arg3: Color.
; Return:     Nothing.

NCFillRect proc uses xbx hDC:HDC, pRect:POINTER, dColor:COLORREF
  invoke GetStockObject, DC_BRUSH
  mov xbx, xax
  invoke SetDCBrushColor, hDC, dColor
  invoke FillRect, hDC, pRect, xbx
  ret
NCFillRect endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCFillMenuGaps
; Purpose:    Fill the strips that stay free around the menu band.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: Device context HANDLE of the window.
;             Arg3: -> NC_METRICS structure.
; Return:     Nothing.
; Note:       DefWindowProc places the menu band SM_CXSIZEFRAME + SM_CXPADDEDBORDER pixels inside
;             the window rectangle, whatever the theme metrics are. With a thinner custom border
;             a strip stays free on the left and on the right of the band, which nobody paints.
;             The fill color is the background color of the menu bar (NCMenuBarColor). The same
;             color closes the rows that can stay free above and below the band.

NCFillMenuGaps proc uses xbx xdi hWnd:HWND, hDC:HDC, pNCM:PNC_METRICS
  local MBI:MENUBARINFO, WRect:RECT, Rect:RECT, Pt:POINT, dColor:COLORREF
  local dBandLeft:DWORD, dBandRight:DWORD, dBandTop:DWORD, dBandBottom:DWORD
  local dBarTop:DWORD, dBarBottom:DWORD
  local dInnerLeft:DWORD, dInnerRight:DWORD

  invoke GetMenu, hWnd
  .if xax == NULL
    ret
  .endif
  mov MBI.cbSize, sizeof(MENUBARINFO)
  invoke GetMenuBarInfo, hWnd, OBJID_MENU, 0, addr MBI
  .if eax == FALSE
    ret
  .endif
  mov xdi, pNCM
  invoke GetWindowRect, hWnd, addr WRect

  ;--- Vertical extent -----------------------------------------------------------------------
  ;Never taken from rcBar. This procedure paints on the DC of the WHOLE window, the client area
  ;included, and nobody erases what is painted there. The menu band lies by construction between
  ;the lower edge of the own caption and the upper edge of the client area, both known exactly.
  mov eax, [xdi].NC_METRICS.FrameRect.top
  add eax, [xdi].NC_METRICS.dCaption
  mov dBandTop, eax
  mov Pt.x, 0
  mov Pt.y, 0
  invoke ClientToScreen, hWnd, addr Pt
  mov eax, Pt.y
  sub eax, WRect.top
  mov dBandBottom, eax

  ;While a window is maximized or restored, the client rectangle and the frame are updated one
  ;after the other. A band of zero height or an absurd one means such a transition: painting
  ;then would leave a colored strip somewhere in the client area.
  mov eax, dBandBottom
  sub eax, dBandTop
  .if sdword ptr eax <= 0
    ret
  .endif
  mov ecx, [xdi].NC_METRICS.dCaption
  add ecx, ecx
  add ecx, ecx                                          ;4 * caption height is already generous
  .if sdword ptr eax > ecx
    ret
  .endif

  ;--- Horizontal extent, clamped into the frame ----------------------------------------------
  mov eax, [xdi].NC_METRICS.FrameRect.left
  add eax, [xdi].NC_METRICS.dBorder
  mov dInnerLeft, eax
  mov eax, [xdi].NC_METRICS.FrameRect.right
  sub eax, [xdi].NC_METRICS.dBorder
  mov dInnerRight, eax

  mov eax, MBI.rcBar.left
  sub eax, WRect.left
  .if sdword ptr eax < dInnerLeft
    mov eax, dInnerLeft
  .endif
  .if sdword ptr eax > dInnerRight
    mov eax, dInnerRight
  .endif
  mov dBandLeft, eax

  mov eax, MBI.rcBar.right
  sub eax, WRect.left
  .if sdword ptr eax > dInnerRight
    mov eax, dInnerRight
  .endif
  .if sdword ptr eax < dInnerLeft
    mov eax, dInnerLeft
  .endif
  mov dBandRight, eax

  ;--- Fill color --------------------------------------------------------------------------------
  invoke NCMenuBarColor, hWnd
  mov dColor, eax

  ;--- Left strip, between the custom border and the band --------------------------------------
  mov eax, dBandTop
  mov Rect.top, eax
  mov eax, dBandBottom
  mov Rect.bottom, eax
  mov eax, dInnerLeft
  mov Rect.left, eax
  mov eax, dBandLeft
  mov Rect.right, eax
  .if sdword ptr eax > Rect.left
    invoke NCFillRect, hDC, addr Rect, dColor
  .endif

  ;--- Right strip -------------------------------------------------------------------------------
  mov eax, dBandRight
  mov Rect.left, eax
  mov eax, dInnerRight
  mov Rect.right, eax
  .if sdword ptr eax > Rect.left
    invoke NCFillRect, hDC, addr Rect, dColor
  .endif

  ;--- Strips above and below the band -----------------------------------------------------------
  ;The band doesn't necessarily fill the whole height between the caption and the client area.
  ;What DefWindowProc reserves for the menu in WM_NCCALCSIZE and what GetMenuBarInfo reports as
  ;rcBar can differ by a pixel, and such a row belongs to nobody: the OS paints the band only,
  ;the client area begins below it and the frame around it is painted elsewhere. The row keeps
  ;whatever stood on the screen before and shows up as a dashed line of old pixels under the
  ;menu. Both strips are clamped into the known band height, so a disagreement in either
  ;direction is covered.
  mov eax, MBI.rcBar.top
  sub eax, WRect.top
  .if sdword ptr eax < dBandTop
    mov eax, dBandTop
  .endif
  .if sdword ptr eax > dBandBottom
    mov eax, dBandBottom
  .endif
  mov dBarTop, eax

  mov eax, MBI.rcBar.bottom
  sub eax, WRect.top
  .if sdword ptr eax > dBandBottom
    mov eax, dBandBottom
  .endif
  .if sdword ptr eax < dBandTop
    mov eax, dBandTop
  .endif
  mov dBarBottom, eax

  mov eax, dBandLeft
  mov Rect.left, eax
  mov eax, dBandRight
  mov Rect.right, eax
  .if sdword ptr eax > Rect.left
    ;Above the band
    mov eax, dBandTop
    mov Rect.top, eax
    mov eax, dBarTop
    mov Rect.bottom, eax
    .if sdword ptr eax > Rect.top
      invoke NCFillRect, hDC, addr Rect, dColor
    .endif
    ;Below the band
    mov eax, dBarBottom
    mov Rect.top, eax
    mov eax, dBandBottom
    mov Rect.bottom, eax
    .if sdword ptr eax > Rect.top
      invoke NCFillRect, hDC, addr Rect, dColor
    .endif
  .endif
  ret
NCFillMenuGaps endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCKeepsMenu
; Purpose:    Check if the theme keeps the menu bar of the window.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: -> NC_THEME structure or NULL.
; Return:     eax = TRUE / FALSE.
; Note:       A child window never has a menu bar, so NCF_KEEP_MENU is ignored for it. This
;             matters: the flag lets DefWindowProc reserve ITS frame in WM_NCCALCSIZE and only
;             corrects the difference afterwards, so on an MDI child the band between the custom
;             border and that frame stayed unpainted, and the scroll bars were pushed under it.
;             Every NCF_KEEP_MENU decision of this file goes through this procedure.

NCKeepsMenu proc hWnd:HWND, pTheme:PNC_THEME
  mov xax, pTheme
  .if xax != NULL
    .ifBitSet [xax].NC_THEME.dFlags, NCF_KEEP_MENU
      invoke GetWindowLongPtr, hWnd, GWL_STYLE
      and eax, WS_CHILD
      .if eax == 0
        mov eax, TRUE
        ret
      .endif
    .endif
  .endif
  xor eax, eax
  ret
NCKeepsMenu endp

; --------------------------------------------------------------------------------------------------
; Scroll bars of the window (WS_VSCROLL, WS_HSCROLL)
; --------------------------------------------------------------------------------------------------
; The standard scroll bars are part of the non client area. DefWindowProc reserves their space in
; WM_NCCALCSIZE, paints them in WM_NCPAINT and reports them in WM_NCHITTEST. The custom frame
; replaces all three, so all three have to account for them, otherwise the bars are painted over
; by the frame or not at all. The OS keeps doing the rest (tracking, arrows, thumb, redraw while
; scrolling): it places the bars from the client rectangle, the vertical bar at its right edge
; (left edge with WS_EX_LEFTSCROLLBAR) and the horizontal bar below it, so reserving the space
; next to the client area is all that is needed to bring them to the right place.
; Not supported: hot tracking of the arrows. It would require WM_NCMOUSEMOVE and WM_NCMOUSELEAVE
; to reach DefWindowProc, which would then also redraw the caption buttons of the OS.

; --------------------------------------------------------------------------------------------------
; Procedure:  NCReserveScrollBars
; Purpose:    Remove the space of the scroll bars from a proposed client rectangle.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: -> RECT, proposed client rectangle, any coordinate system.
; Return:     Nothing.

NCReserveScrollBars proc uses xbx hWnd:HWND, pRect:POINTER
  local dStyle:DWORD, dExStyle:DWORD

  invoke GetWindowLongPtr, hWnd, GWL_STYLE
  mov dStyle, eax
  invoke GetWindowLongPtr, hWnd, GWL_EXSTYLE
  mov dExStyle, eax
  mov xbx, pRect
  .ifBitSet dStyle, WS_VSCROLL
    invoke GetSystemMetrics, SM_CXVSCROLL
    .ifBitSet dExStyle, WS_EX_LEFTSCROLLBAR
      add [xbx].RECT.left, eax
    .else
      sub [xbx].RECT.right, eax
    .endif
    mov eax, [xbx].RECT.left
    .if sdword ptr [xbx].RECT.right < eax               ;Never a negative width
      mov [xbx].RECT.right, eax
    .endif
  .endif
  .ifBitSet dStyle, WS_HSCROLL
    invoke GetSystemMetrics, SM_CYHSCROLL
    sub [xbx].RECT.bottom, eax
    mov eax, [xbx].RECT.top
    .if sdword ptr [xbx].RECT.bottom < eax              ;Never a negative height
      mov [xbx].RECT.bottom, eax
    .endif
  .endif
  ret
NCReserveScrollBars endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCGetScrollArea
; Purpose:    Deliver the client rectangle and the rectangle that client area and scroll bars
;             cover together, the corner between both bars included.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: -> RECT receiving the client rectangle in screen coordinates.
;             Arg3: -> RECT receiving the extended rectangle in screen coordinates.
; Return:     eax = Non zero if the window has at least one scroll bar. Both rectangles are
;                   delivered in any case.

NCGetScrollArea proc uses xbx xdi hWnd:HWND, pClient:POINTER, pArea:POINTER
  local Pt:POINT, dStyle:DWORD, dExStyle:DWORD

  invoke GetWindowLongPtr, hWnd, GWL_STYLE
  mov dStyle, eax
  invoke GetWindowLongPtr, hWnd, GWL_EXSTYLE
  mov dExStyle, eax

  ;Client rectangle in screen coordinates
  mov xbx, pClient
  invoke GetClientRect, hWnd, xbx
  m2z Pt.x
  m2z Pt.y
  invoke ClientToScreen, hWnd, addr Pt
  mov eax, Pt.x
  add [xbx].RECT.left, eax
  add [xbx].RECT.right, eax
  mov eax, Pt.y
  add [xbx].RECT.top, eax
  add [xbx].RECT.bottom, eax

  ;Extended by the scroll bars
  mov xdi, pArea
  m2m [xdi].RECT.left, [xbx].RECT.left, eax
  m2m [xdi].RECT.top, [xbx].RECT.top, eax
  m2m [xdi].RECT.right, [xbx].RECT.right, eax
  m2m [xdi].RECT.bottom, [xbx].RECT.bottom, eax
  .ifBitSet dStyle, WS_VSCROLL
    invoke GetSystemMetrics, SM_CXVSCROLL
    .ifBitSet dExStyle, WS_EX_LEFTSCROLLBAR
      sub [xdi].RECT.left, eax
    .else
      add [xdi].RECT.right, eax
    .endif
  .endif
  .ifBitSet dStyle, WS_HSCROLL
    invoke GetSystemMetrics, SM_CYHSCROLL
    add [xdi].RECT.bottom, eax
  .endif

  mov eax, dStyle
  and eax, WS_VSCROLL or WS_HSCROLL
  ret
NCGetScrollArea endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCScrollBarRgn
; Purpose:    Create a region that covers the scroll bars of a window, without the corner between
;             them (see NCPaintSizeBox).
; Arguments:  Arg1: Window HANDLE.
; Return:     xax = Region HANDLE in screen coordinates, as WM_NCPAINT expects it, or NULL if the
;                   window has no scroll bar. The caller owns the region.
; Note:       The corner is left out on purpose. DefWindowProc places the size box it draws there
;             from its OWN frame metrics, not from the client rectangle as it does with the bars,
;             so with a custom frame it lands SM_CXSIZEFRAME + SM_CXPADDEDBORDER - dBorder pixels
;             away from the corner.

NCScrollBarRgn proc uses xbx hWnd:HWND
  local CRect:RECT, ARect:RECT, BarRect:RECT, hBarRgn:HRGN

  invoke NCGetScrollArea, hWnd, addr CRect, addr ARect
  .if eax == 0
    xor eax, eax
    ret
  .endif
  xor ebx, ebx                                          ;Region in construction, none yet

  ;Vertical bar, beside the client area
  mov eax, CRect.left
  .if sdword ptr ARect.left < eax                       ;WS_EX_LEFTSCROLLBAR
    m2m BarRect.left, ARect.left, ecx
    mov BarRect.right, eax
  .else
    m2m BarRect.left, CRect.right, ecx
    m2m BarRect.right, ARect.right, ecx
  .endif
  m2m BarRect.top, CRect.top, ecx
  m2m BarRect.bottom, CRect.bottom, ecx
  mov eax, BarRect.left
  .if sdword ptr BarRect.right > eax
    invoke CreateRectRgnIndirect, addr BarRect
    mov xbx, xax
  .endif

  ;Horizontal bar, below the client area
  m2m BarRect.left, CRect.left, ecx
  m2m BarRect.right, CRect.right, ecx
  m2m BarRect.top, CRect.bottom, ecx
  m2m BarRect.bottom, ARect.bottom, ecx
  mov eax, BarRect.top
  .if sdword ptr BarRect.bottom > eax
    invoke CreateRectRgnIndirect, addr BarRect
    .if xax != NULL
      .if xbx == NULL
        mov xbx, xax
      .else
        mov hBarRgn, xax
        invoke CombineRgn, xbx, xbx, hBarRgn, RGN_OR
        invoke DeleteObject, hBarRgn
      .endif
    .endif
  .endif
  mov xax, xbx
  ret
NCScrollBarRgn endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCPaintSizeBox
; Purpose:    Paint the corner between the two scroll bars of a window, with a size grip if the
;             window can be resized with the mouse.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: TRUE if the window can be resized with the mouse.
; Return:     Nothing.
; Note:       See NCScrollBarRgn. The grip points to the lower right corner, or to the lower left
;             one with WS_EX_LEFTSCROLLBAR, which matches the hit test code of NCScrollHitTest.

NC_BOTH_SCROLLBARS equ   WS_VSCROLL or WS_HSCROLL

NCPaintSizeBox proc uses xbx hWnd:HWND, bSizeable:DWORD
  local CRect:RECT, ARect:RECT, Box:RECT, WRect:RECT, dState:DWORD, hBrush:HBRUSH

  invoke GetWindowLongPtr, hWnd, GWL_STYLE
  and eax, NC_BOTH_SCROLLBARS
  .if eax != NC_BOTH_SCROLLBARS
    ret                                                 ;No corner without both bars
  .endif
  invoke NCGetScrollArea, hWnd, addr CRect, addr ARect
  mov dState, DFCS_SCROLLSIZEGRIP
  mov eax, CRect.left
  .if sdword ptr ARect.left < eax                       ;WS_EX_LEFTSCROLLBAR
    m2m Box.left, ARect.left, ecx
    mov Box.right, eax
    mov dState, DFCS_SCROLLSIZEGRIPRIGHT
  .else
    m2m Box.left, CRect.right, ecx
    m2m Box.right, ARect.right, ecx
  .endif
  m2m Box.top, CRect.bottom, ecx
  m2m Box.bottom, ARect.bottom, ecx

  ;Screen -> window relative
  invoke GetWindowRect, hWnd, addr WRect
  mov eax, WRect.left
  sub Box.left, eax
  sub Box.right, eax
  mov eax, WRect.top
  sub Box.top, eax
  sub Box.bottom, eax

  invoke GetWindowDC, hWnd
  .if xax != NULL
    mov xbx, xax
    invoke GetSysColorBrush, COLOR_BTNFACE
    mov hBrush, xax
    invoke FillRect, xbx, addr Box, hBrush
    .if bSizeable != FALSE
      invoke DrawFrameControl, xbx, addr Box, DFC_SCROLL, dState
    .endif
    invoke ReleaseDC, hWnd, xbx
  .endif
  ret
NCPaintSizeBox endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCIsSizeable
; Purpose:    Check if a window with a custom frame can be resized with the mouse.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: -> NC_THEME structure.
; Return:     eax = TRUE / FALSE.

NCIsSizeable proc hWnd:HWND, pTheme:PNC_THEME
  mov xax, pTheme
  .if xax != NULL
    .ifBitSet [xax].NC_THEME.dFlags, NCF_SIZEABLE
      invoke IsZoomed, hWnd
      .if eax == FALSE
        invoke GetWindowLongPtr, hWnd, GWL_STYLE
        and eax, WS_THICKFRAME
        .if eax != 0
          mov eax, TRUE
          ret
        .endif
      .endif
    .endif
  .endif
  xor eax, eax
  ret
NCIsSizeable endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCScrollHitTest
; Purpose:    Hit test of the scroll bars of a window.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: Horizontal screen coordinate.
;             Arg3: Vertical screen coordinate.
;             Arg4: TRUE if the window can be resized with the mouse.
; Return:     eax = HTVSCROLL, HTHSCROLL or the code of the corner between both bars, which sizes
;                   the window like the size box of the OS does. Zero if the point is not on a
;                   scroll bar.

NCScrollHitTest proc hWnd:HWND, sdPosX:SDWORD, sdPosY:SDWORD, bSizeable:DWORD
  local CRect:RECT, ARect:RECT

  invoke NCGetScrollArea, hWnd, addr CRect, addr ARect
  .if eax == 0
    ret                                                 ;eax = 0, no scroll bar at all
  .endif
  mov eax, sdPosX
  mov ecx, sdPosY
  ;Outside of client area and bars
  .if sdword ptr eax < ARect.left || sdword ptr eax >= ARect.right || \
      sdword ptr ecx < ARect.top || sdword ptr ecx >= ARect.bottom
    xor eax, eax
    ret
  .endif
  ;Inside the client area
  .if sdword ptr eax >= CRect.left && sdword ptr eax < CRect.right && \
      sdword ptr ecx >= CRect.top && sdword ptr ecx < CRect.bottom
    xor eax, eax
    ret
  .endif
  ;On a bar or on the corner
  .if sdword ptr eax >= CRect.left && sdword ptr eax < CRect.right
    mov eax, HTHSCROLL                                  ;Below the client area
  .elseif sdword ptr ecx >= CRect.top && sdword ptr ecx < CRect.bottom
    mov eax, HTVSCROLL                                  ;Beside the client area
  .elseif bSizeable != FALSE
    .if sdword ptr eax < CRect.left
      mov eax, HTBOTTOMLEFT                             ;WS_EX_LEFTSCROLLBAR
    .else
      mov eax, HTBOTTOMRIGHT
    .endif
  .else
    mov eax, HTBORDER                                   ;Inert corner
  .endif
  ret
NCScrollHitTest endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCPtInRect
; Purpose:    Check if a point lies inside a rectangle. Replacement of PtInRect, that passes the
;             POINT structure by value.
; Arguments:  Arg1: -> RECT structure.
;             Arg2: x coordinate.
;             Arg3: y coordinate.
; Return:     eax = TRUE / FALSE.

NCPtInRect proc pRect:POINTER, dPosX:DWORD, dPosY:DWORD
  mov xcx, pRect
  mov eax, dPosX
  .if sdword ptr eax >= [xcx].RECT.left
    .if sdword ptr eax < [xcx].RECT.right
      mov eax, dPosY
      .if sdword ptr eax >= [xcx].RECT.top
        .if sdword ptr eax < [xcx].RECT.bottom
          mov eax, TRUE
          ret
        .endif
      .endif
    .endif
  .endif
  xor eax, eax
  ret
NCPtInRect endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCSetButtonRect
; Purpose:    Calculate the rectangle of a caption button and advance the right edge.
; Arguments:  Arg1: -> Destination RECT structure.
;             Arg2: -> DWORD holding the current right edge (updated on return).
;             Arg3: Top coordinate.
;             Arg4: Bottom coordinate.
;             Arg5: Button width.
;             Arg6: TRUE if the button is present, otherwise the rectangle is emptied.
; Return:     Nothing.

NCSetButtonRect proc pRect:POINTER, pRight:POINTER, dTop:DWORD, dBottom:DWORD, \
                     dWidth:DWORD, bPresent:DWORD
  mov xcx, pRect
  .if bPresent != FALSE
    mov xdx, pRight
    mov eax, [xdx]
    mov [xcx].RECT.right, eax
    sub eax, dWidth
    mov [xcx].RECT.left, eax
    mov [xdx], eax
    mov eax, dTop
    mov [xcx].RECT.top, eax
    mov eax, dBottom
    mov [xcx].RECT.bottom, eax
  .else
    xor eax, eax
    mov [xcx].RECT.left, eax
    mov [xcx].RECT.top, eax
    mov [xcx].RECT.right, eax
    mov [xcx].RECT.bottom, eax
  .endif
  ret
NCSetButtonRect endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCCalcMetrics
; Purpose:    Calculate all non client metrics and rectangles of a window. All resulting
;             coordinates are window relative, that means (0,0) is the upper left corner of the
;             window rectangle, as needed to paint on the DC returned by GetWindowDC.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: -> NC_THEME structure.
;             Arg3: -> RECT structure containing the window rectangle (any origin).
;             Arg4: -> NC_METRICS structure to fill.
; Return:     Nothing.
; Note:       A maximized window is inflated by the size of the sizing frame. dOffsetX/dOffsetY
;             compensate this inflation, so that the visible frame is always described by
;             FrameRect.

NCCalcMetrics proc uses xbx xdi hWnd:HWND, pTheme:PNC_THEME, pWndRect:POINTER, pNCM:PNC_METRICS, \
                     pInsets:POINTER
  local dPadded:DWORD, dRight:DWORD, dTop:DWORD, dBottom:DWORD, dPresent:DWORD
  local dInsetR:DWORD                                 ;Right frame margin, see the geometry note

  mov xbx, pTheme
  mov xdi, pNCM

  ;--- Frame inset ------------------------------------------------------------------------------
  ; Inset of the visible frame.
  ; The window rectangle of a restored window is larger than the window one sees: the
  ; resizing border on the left, the right and the bottom side is invisible. pInsets
  ; delivers those margins (NCF_KEEP_SIZE), so that FrameRect describes the VISIBLE
  ; window in both states and the custom border ends up where the border of a native
  ; window is, directly beside the client area. The margins themselves are clipped away
  ; by the window region that OnWindowPosChanged applies.
  ; A maximized window is the mirror image: the OS inflates its rectangle by the sizing
  ; frame, and the same three offsets take that up.
  m2z [xdi].NC_METRICS.dOffsetX
  m2z [xdi].NC_METRICS.dOffsetY
  m2z [xdi].NC_METRICS.dOffsetB
  m2z dInsetR
  invoke IsZoomed, hWnd
  .if eax != FALSE
    invoke GetSystemMetrics, SM_CXPADDEDBORDER
    mov dPadded, eax
    invoke GetSystemMetrics, SM_CXSIZEFRAME
    add eax, dPadded
    mov [xdi].NC_METRICS.dOffsetX, eax
    mov dInsetR, eax
    invoke GetSystemMetrics, SM_CYSIZEFRAME
    add eax, dPadded
    mov [xdi].NC_METRICS.dOffsetY, eax
    mov [xdi].NC_METRICS.dOffsetB, eax
  .elseif pInsets != NULL
    mov xcx, pInsets
    m2m [xdi].NC_METRICS.dOffsetX, [xcx].RECT.left, eax
    m2m [xdi].NC_METRICS.dOffsetY, [xcx].RECT.top, eax
    m2m [xdi].NC_METRICS.dOffsetB, [xcx].RECT.bottom, eax
    m2m dInsetR, [xcx].RECT.right, eax
  .endif

  ;--- Visible frame size -----------------------------------------------------------------------
  mov xcx, pWndRect
  mov eax, [xcx].RECT.right
  sub eax, [xcx].RECT.left
  sub eax, [xdi].NC_METRICS.dOffsetX
  sub eax, dInsetR
  mov [xdi].NC_METRICS.dWidth, eax
  mov eax, [xcx].RECT.bottom
  sub eax, [xcx].RECT.top
  sub eax, [xdi].NC_METRICS.dOffsetY
  sub eax, [xdi].NC_METRICS.dOffsetB
  mov [xdi].NC_METRICS.dHeight, eax

  ;--- Caption band height ----------------------------------------------------------------------
  ; With NCF_KEEP_MENU the caption height is not free. DefWindowProc places the menu
  ; band at the bottom of the NATIVE caption and that band cannot be moved, so a theme
  ; asking for another dCaptionHeight would get its menu inside the custom caption or
  ; an unpainted strip above the client area. The native geometry is used instead.
  invoke NCKeepsMenu, hWnd, xbx
  .if eax != FALSE
    xor eax, eax                                        ;Select the native caption band height
  .else
    mov eax, [xbx].NC_THEME.dCaptionHeight
  .endif
  .if eax == 0
    ;SM_CYCAPTION + SM_CYSIZEFRAME + SM_CXPADDEDBORDER is the height of the native caption band
    invoke GetSystemMetrics, SM_CYCAPTION
    mov dPadded, eax
    invoke GetSystemMetrics, SM_CYSIZEFRAME
    add eax, dPadded
    mov dPadded, eax
    invoke GetSystemMetrics, SM_CXPADDEDBORDER
    add eax, dPadded
  .endif
  mov [xdi].NC_METRICS.dCaption, eax

  ;--- Frame thickness --------------------------------------------------------------------------
  ;The VISIBLE border of a native window is a single pixel line, independently of the DPI. The
  ;rest of SM_CXSIZEFRAME is the invisible grab area, which the hit test handles separately.
  mov eax, [xbx].NC_THEME.dBorderWidth
  .if eax == 0
    mov eax, 1
  .endif
  mov [xdi].NC_METRICS.dBorder, eax

  ;--- Bottom band ------------------------------------------------------------------------------
  xor eax, eax
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_BOTTOM_BAND
    mov eax, [xbx].NC_THEME.dBottomHeight
  .endif
  mov [xdi].NC_METRICS.dBottom, eax

  ;--- Caption button width ---------------------------------------------------------------------
  mov eax, [xbx].NC_THEME.dButtonWidth
  .if eax == 0
    ;A native caption button measures 45 x 31 pixels at 96 dpi
    invoke MulDiv, [xdi].NC_METRICS.dCaption, 45, 31
  .endif
  mov [xdi].NC_METRICS.dButton, eax

  ;--- Caption icon size ------------------------------------------------------------------------
  mov eax, [xbx].NC_THEME.dIconSize
  .if eax == 0
    invoke GetSystemMetrics, SM_CXSMICON
  .endif
  mov [xdi].NC_METRICS.dIcon, eax

  ;--- Padding ----------------------------------------------------------------------------------
  ;Measured on a native window: its caption icon starts 10 pixels from the visible left edge and
  ;its title 4 pixels behind the icon. The 10 are the single border pixel plus this padding, the
  ;4 are half of it, so a theme that defines no padding of its own places icon and title exactly
  ;where the OS has them and nothing moves when the theme is installed.
  mov eax, [xbx].NC_THEME.dPadding
  .if eax == 0
    mov eax, 9
  .endif
  mov [xdi].NC_METRICS.dPadding, eax

  ;--- Caption height of a maximized window -----------------------------------------------------
  ;A maximized window rectangle is inflated by the sizing frame and that part lies off screen.
  ;The VISIBLE caption is therefore shorter by exactly dOffsetY. The OS shortens its own caption
  ;the same way and places the menu bar of DefWindowProc at dOffsetY + SM_CYCAPTION. Keeping the
  ;full height here pushes the client area dOffsetY below the menu and leaves an unpainted strip.
  ;The button width above is calculated from the full height on purpose, a maximized window keeps
  ;the button width of a restored one.
  mov ecx, [xdi].NC_METRICS.dOffsetY
  .if ecx != 0
    mov eax, [xdi].NC_METRICS.dCaption
    sub eax, ecx
    .if sdword ptr eax < 1
      mov eax, 1
    .endif
    mov [xdi].NC_METRICS.dCaption, eax
  .endif

  ;--- Visible frame rectangle ------------------------------------------------------------------
  mov eax, [xdi].NC_METRICS.dOffsetX
  mov [xdi].NC_METRICS.FrameRect.left, eax
  add eax, [xdi].NC_METRICS.dWidth
  mov [xdi].NC_METRICS.FrameRect.right, eax
  mov eax, [xdi].NC_METRICS.dOffsetY
  mov [xdi].NC_METRICS.FrameRect.top, eax
  add eax, [xdi].NC_METRICS.dHeight
  mov [xdi].NC_METRICS.FrameRect.bottom, eax

  ;--- Caption buttons, laid out from the right edge to the left --------------------------------
  mov eax, [xdi].NC_METRICS.FrameRect.right
  sub eax, [xdi].NC_METRICS.dBorder                   ;No side border in the caption
  mov dRight, eax
  mov eax, [xdi].NC_METRICS.FrameRect.top
  add eax, [xdi].NC_METRICS.dBorder
  mov dTop, eax
  mov eax, [xdi].NC_METRICS.FrameRect.top
  add eax, [xdi].NC_METRICS.dCaption
  mov dBottom, eax

  xor eax, eax
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_BTN_CLOSE
    mov eax, TRUE
  .endif
  mov dPresent, eax
  invoke NCSetButtonRect, addr [xdi].NC_METRICS.CloseRect, addr dRight, dTop, dBottom, \
                          [xdi].NC_METRICS.dButton, dPresent

  xor eax, eax
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_BTN_MAXIMIZE
    mov eax, TRUE
  .endif
  mov dPresent, eax
  invoke NCSetButtonRect, addr [xdi].NC_METRICS.MaxRect, addr dRight, dTop, dBottom, \
                          [xdi].NC_METRICS.dButton, dPresent

  xor eax, eax
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_BTN_MINIMIZE
    mov eax, TRUE
  .endif
  mov dPresent, eax
  invoke NCSetButtonRect, addr [xdi].NC_METRICS.MinRect, addr dRight, dTop, dBottom, \
                          [xdi].NC_METRICS.dButton, dPresent

  xor eax, eax
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_BTN_HELP
    mov eax, TRUE
  .endif
  mov dPresent, eax
  invoke NCSetButtonRect, addr [xdi].NC_METRICS.HelpRect, addr dRight, dTop, dBottom, \
                          [xdi].NC_METRICS.dButton, dPresent

  ;--- Caption icon -----------------------------------------------------------------------------
  mov eax, [xdi].NC_METRICS.FrameRect.left
  add eax, [xdi].NC_METRICS.dBorder                   ;No side border in the caption
  add eax, [xdi].NC_METRICS.dPadding
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_SHOW_ICON
    mov [xdi].NC_METRICS.IconRect.left, eax
    add eax, [xdi].NC_METRICS.dIcon
    mov [xdi].NC_METRICS.IconRect.right, eax
    ;Vertically centered in the whole caption band. The top border is part of the band and the
    ;OS centers over it as well, so leaving it out of the calculation puts the icon one pixel
    ;below the place a native window gives it.
    mov ecx, [xdi].NC_METRICS.dCaption
    sub ecx, [xdi].NC_METRICS.dIcon
    sar ecx, 1
    add ecx, [xdi].NC_METRICS.FrameRect.top
    mov [xdi].NC_METRICS.IconRect.top, ecx
    add ecx, [xdi].NC_METRICS.dIcon
    mov [xdi].NC_METRICS.IconRect.bottom, ecx
    ;The text starts behind the icon. Half the padding, not a whole one: the icon already carries
    ;transparent margin of its own and a full padding pushes the title visibly to the right.
    mov eax, [xdi].NC_METRICS.IconRect.right
    mov ecx, [xdi].NC_METRICS.dPadding
    sar ecx, 1
    add eax, ecx
  .else
    xor ecx, ecx
    mov [xdi].NC_METRICS.IconRect.left, ecx
    mov [xdi].NC_METRICS.IconRect.top, ecx
    mov [xdi].NC_METRICS.IconRect.right, ecx
    mov [xdi].NC_METRICS.IconRect.bottom, ecx
  .endif

  ;--- Caption text area ------------------------------------------------------------------------
  mov [xdi].NC_METRICS.CaptionRect.left, eax
  mov eax, dRight
  sub eax, [xdi].NC_METRICS.dPadding
  mov [xdi].NC_METRICS.CaptionRect.right, eax
  mov eax, [xdi].NC_METRICS.FrameRect.top
  add eax, [xdi].NC_METRICS.dBorder
  mov [xdi].NC_METRICS.CaptionRect.top, eax
  mov eax, [xdi].NC_METRICS.FrameRect.top
  add eax, [xdi].NC_METRICS.dCaption
  mov [xdi].NC_METRICS.CaptionRect.bottom, eax
  ;Avoid an inverted rectangle on very narrow windows
  mov eax, [xdi].NC_METRICS.CaptionRect.left
  .if sdword ptr eax > [xdi].NC_METRICS.CaptionRect.right
    mov [xdi].NC_METRICS.CaptionRect.right, eax
  .endif
  ret
NCCalcMetrics endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCGradientFill
; Purpose:    Fill a rectangle with a vertical gradient. msimg32.dll is not needed.
; Arguments:  Arg1: Device context HANDLE.
;             Arg2: -> RECT structure.
;             Arg3: Start color (top).
;             Arg4: End color (bottom).
; Return:     Nothing.

NCGradientFill proc uses xbx xdi hDC:HDC, pRect:POINTER, dColor1:COLORREF, dColor2:COLORREF
  local Band:RECT, hBrush:HBRUSH, dSteps:DWORD, dDenom:DWORD, dIndex:DWORD, dHeight:DWORD
  local dRed:DWORD, dGreen:DWORD, dBlue:DWORD, dDeltaR:DWORD, dDeltaG:DWORD, dDeltaB:DWORD, dColor:COLORREF

  mov xdi, pRect
  mov eax, [xdi].RECT.bottom
  sub eax, [xdi].RECT.top
  mov dHeight, eax
  .if sdword ptr eax <= 0
    ret
  .endif

  ;Limit the number of color bands
  mov dSteps, eax
  .if eax > 64
    mov dSteps, 64
  .endif
  mov eax, dSteps
  dec eax
  .if eax == 0
    inc eax
  .endif
  mov dDenom, eax

  ;Split the start color into its components (0x00BBGGRR)
  mov eax, dColor1
  movzx ecx, al
  mov dRed, ecx
  shr eax, 8
  movzx ecx, al
  mov dGreen, ecx
  shr eax, 8
  movzx ecx, al
  mov dBlue, ecx

  ;Calculate the component deltas
  mov eax, dColor2
  movzx ecx, al
  sub ecx, dRed
  mov dDeltaR, ecx
  shr eax, 8
  movzx ecx, al
  sub ecx, dGreen
  mov dDeltaG, ecx
  shr eax, 8
  movzx ecx, al
  sub ecx, dBlue
  mov dDeltaB, ecx

  invoke GetStockObject, DC_BRUSH
  mov hBrush, xax
  m2m Band.left, [xdi].RECT.left, eax
  m2m Band.right, [xdi].RECT.right, eax
  m2z dIndex
  .while TRUE
    mov eax, dIndex
    .break .if eax >= dSteps

    ;Band rectangle
    invoke MulDiv, dHeight, dIndex, dSteps
    add eax, [xdi].RECT.top
    mov Band.top, eax
    mov eax, dIndex
    inc eax
    invoke MulDiv, dHeight, eax, dSteps
    add eax, [xdi].RECT.top
    mov Band.bottom, eax

    ;Band color
    invoke MulDiv, dDeltaR, dIndex, dDenom
    add eax, dRed
    mov dColor, eax
    invoke MulDiv, dDeltaG, dIndex, dDenom
    add eax, dGreen
    shl eax, 8
    or dColor, eax
    invoke MulDiv, dDeltaB, dIndex, dDenom
    add eax, dBlue
    shl eax, 16
    or dColor, eax

    invoke SetDCBrushColor, hDC, dColor
    invoke FillRect, hDC, addr Band, hBrush
    inc dIndex
  .endw
  ret
NCGradientFill endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCHazardStripes
; Purpose:    Overlay diagonal warning stripes on a rectangle.
; Arguments:  Arg1: Device context HANDLE.
;             Arg2: -> RECT structure.
;             Arg3: Stripe color.
;             Arg4: Stripe width.
; Return:     Nothing.

NCHazardStripes proc uses xbx xdi hDC:HDC, pRect:POINTER, dColor:COLORREF, dWidth:DWORD
  local hPen:HPEN, hOldPen:HPEN, dPosX:DWORD, dEnd:DWORD, dHeight:DWORD, dStep:DWORD
  local dX1:DWORD, dY1:DWORD, dX2:DWORD, dY2:DWORD

  mov xdi, pRect
  mov eax, [xdi].RECT.bottom
  sub eax, [xdi].RECT.top
  mov dHeight, eax
  .if sdword ptr eax <= 0
    ret
  .endif
  mov eax, dWidth
  .if eax == 0
    mov eax, 6
  .endif
  add eax, eax
  add eax, eax                                          ;Step = 4 * stripe width
  mov dStep, eax

  invoke SaveDC, hDC
  invoke IntersectClipRect, hDC, [xdi].RECT.left, [xdi].RECT.top, \
                                 [xdi].RECT.right, [xdi].RECT.bottom
  invoke CreatePen, PS_SOLID, dWidth, dColor
  mov hPen, xax
  invoke SelectObject, hDC, xax
  mov hOldPen, xax

  mov eax, [xdi].RECT.left
  sub eax, dHeight
  mov dPosX, eax
  m2m dEnd, [xdi].RECT.right, eax
  .while TRUE
    mov eax, dPosX
    .break .if sdword ptr eax > dEnd
    mov dX1, eax
    m2m dY1, [xdi].RECT.bottom, ecx
    add eax, dHeight
    mov dX2, eax
    m2m dY2, [xdi].RECT.top, ecx
    invoke MoveToEx, hDC, dX1, dY1, NULL
    invoke LineTo, hDC, dX2, dY2
    mov eax, dPosX
    add eax, dStep
    mov dPosX, eax
  .endw

  invoke SelectObject, hDC, hOldPen
  invoke DeleteObject, hPen
  invoke RestoreDC, hDC, -1
  ret
NCHazardStripes endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCChevrons
; Purpose:    Fill a rectangle with chevrons, all of them pointing to the same side.
; Arguments:  Arg1: Device context HANDLE.
;             Arg2: -> RECT structure.
;             Arg3: Chevron color.
;             Arg4: Thickness of a chevron arm, measured horizontally.
;             Arg5: TRUE = the chevrons point to the left, FALSE = to the right.
; Return:     Nothing.
; Note:       A chevron is drawn as ONE closed polygon of 6 points, not as two lines. Two stroked
;             lines leave a notch where they meet, because a pen joins nothing, and the notch is
;             clearly visible at the small sizes a caption ribbon has.
;             The arms rise at 45 degrees, like the hazard stripes. The distance between two
;             chevrons is twice the arm thickness, which leaves a gap of exactly one arm width at
;             every height of the ribbon.

NCChevrons proc uses xbx xdi hDC:HDC, pRect:POINTER, dColor:COLORREF, dWidth:DWORD, bLeft:DWORD
  local Pts[6]:POINT, hPen:HPEN, hOldPen:HPEN, hOldBrush:HBRUSH
  local dHeight:DWORD, dHalf:DWORD, dTop:DWORD, dBottom:DWORD, dMid:DWORD
  local dPosX:DWORD, dEnd:DWORD, dStep:DWORD, dTip:DWORD, dDir:DWORD

  mov xdi, pRect
  mov eax, [xdi].RECT.bottom
  sub eax, [xdi].RECT.top
  mov dHeight, eax
  .if sdword ptr eax <= 0
    ret
  .endif
  ;An arm thinner than 4 pixels loses its tip, the two halves of the chevron then meet in a
  ;single pixel and the whole ribbon reads as noise instead of as a row of arrows.
  mov eax, dWidth
  .if eax < 4
    mov eax, 4
  .endif
  mov dWidth, eax
  ;Pitch = 3 * arm thickness. With twice the thickness the arms of two neighboring chevrons sit
  ;one arm apart at every height, which the eye reads as a herringbone pattern and no longer as
  ;single arrows. The third arm width is the gap that separates them.
  imul eax, eax, 3
  mov dStep, eax

  m2m dTop, [xdi].RECT.top, ecx
  m2m dBottom, [xdi].RECT.bottom, ecx
  mov eax, dHeight
  sar eax, 1
  mov dHalf, eax                                        ;Horizontal reach of one arm, 45 degrees
  mov eax, dTop
  add eax, dHalf
  mov dMid, eax                                         ;Height of the tip

  ;Direction. The tip and the inner edge of the chevron lie on the same side of the start line,
  ;so one sign serves both and the point calculation below is the same for both directions.
  .if bLeft != FALSE
    mov eax, dHalf
    neg eax
    mov dTip, eax
    mov eax, dWidth
    neg eax
    mov dDir, eax
  .else
    m2m dTip, dHalf, eax
    m2m dDir, dWidth, eax
  .endif

  invoke SaveDC, hDC
  invoke IntersectClipRect, hDC, [xdi].RECT.left, [xdi].RECT.top, \
                                 [xdi].RECT.right, [xdi].RECT.bottom
  invoke CreatePen, PS_SOLID, 1, dColor
  mov hPen, xax
  invoke SelectObject, hDC, xax
  mov hOldPen, xax
  invoke GetStockObject, DC_BRUSH
  invoke SelectObject, hDC, xax
  mov hOldBrush, xax
  invoke SetDCBrushColor, hDC, dColor

  ;A chevron reaches dHalf + dWidth beyond its start line, so the sweep begins and ends that much
  ;outside the rectangle. The chevrons at both ends are cut by the clipping region.
  mov eax, dHalf
  add eax, dWidth
  mov ecx, eax
  mov eax, [xdi].RECT.left
  sub eax, ecx
  mov dPosX, eax
  mov eax, [xdi].RECT.right
  add eax, ecx
  mov dEnd, eax

  lea xbx, Pts
  .while TRUE
    mov eax, dPosX
    .break .if sdword ptr eax > dEnd
    ;Outer edge, top and bottom end
    mov ecx, dTop
    mov [xbx].POINT.x, eax
    mov [xbx].POINT.y, ecx
    mov ecx, dBottom
    mov [xbx + 2*sizeof(POINT)].POINT.x, eax
    mov [xbx + 2*sizeof(POINT)].POINT.y, ecx
    ;Outer tip
    mov ecx, eax
    add ecx, dTip
    mov [xbx + sizeof(POINT)].POINT.x, ecx
    mov ecx, dMid
    mov [xbx + sizeof(POINT)].POINT.y, ecx
    ;Inner edge, bottom and top end
    mov ecx, eax
    add ecx, dDir
    mov [xbx + 3*sizeof(POINT)].POINT.x, ecx
    mov [xbx + 5*sizeof(POINT)].POINT.x, ecx
    mov ecx, dBottom
    mov [xbx + 3*sizeof(POINT)].POINT.y, ecx
    mov ecx, dTop
    mov [xbx + 5*sizeof(POINT)].POINT.y, ecx
    ;Inner tip
    mov ecx, eax
    add ecx, dTip
    add ecx, dDir
    mov [xbx + 4*sizeof(POINT)].POINT.x, ecx
    mov ecx, dMid
    mov [xbx + 4*sizeof(POINT)].POINT.y, ecx

    invoke Polygon, hDC, addr Pts, 6
    mov eax, dPosX
    add eax, dStep
    mov dPosX, eax
  .endw

  invoke SelectObject, hDC, hOldBrush
  invoke SelectObject, hDC, hOldPen
  invoke DeleteObject, hPen
  invoke RestoreDC, hDC, -1
  ret
NCChevrons endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCDrawGlyph
; Purpose:    Draw a caption button glyph centered in a rectangle.
; Arguments:  Arg1: Device context HANDLE.
;             Arg2: -> RECT structure of the button.
;             Arg3: Glyph ID (NCG_xxx).
;             Arg4: Glyph color.
;             Arg5: Glyph size in pixels.
; Return:     Nothing.

;The caption glyphs of the OS come from the symbol font "Segoe MDL2 Assets". The code points are
;outside the ANSI range, so the strings are declared as explicit WIDE characters and drawn with
;the W version of DrawText, independently of the character type the project is built with.
.data
align 2
wszNCGlyphFont  dw 'S','e','g','o','e',' ','M','D','L','2',' ','A','s','s','e','t','s',0
wchNCMinimize   dw 0E921h, 0                            ;ChromeMinimize
wchNCMaximize   dw 0E922h, 0                            ;ChromeMaximize
wchNCRestore    dw 0E923h, 0                            ;ChromeRestore
wchNCClose      dw 0E8BBh, 0                            ;ChromeClose
;The help button carries a plain question mark, not a symbol. It is drawn with the caption font
;of the window, which every Windows version has, instead of with the symbol font, which only
;exists since Windows 8.1 and whose code point for it is not the one the caption uses.
wchNCHelp       dw 003Fh, 0                             ;'?'
.code

; --------------------------------------------------------------------------------------------------
; Procedure:  NCCreateGlyphFont
; Purpose:    Create the caption glyph font in the size the caption band requires.
; Arguments:  Arg1: Caption band height.
; Return:     xax = Font HANDLE or NULL.

NCCreateGlyphFont proc dCaptionHeight:DWORD
  local dHeight:DWORD

  ;The glyph box of the OS is about 1/3 of the caption height
  invoke MulDiv, dCaptionHeight, 10, 31
  .if eax < 8
    mov eax, 8
  .endif
  neg eax
  mov dHeight, eax
  invoke CreateFontW, dHeight, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, \
                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, \
                      DEFAULT_PITCH or FF_DONTCARE, addr wszNCGlyphFont
  ret
NCCreateGlyphFont endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCDrawGlyphText
; Purpose:    Draw a caption glyph with the symbol font of the OS.
; Arguments:  Arg1: Device context HANDLE.
;             Arg2: -> RECT structure of the button.
;             Arg3: Glyph ID (NCG_xxx).
;             Arg4: Glyph color.
;             Arg5: Glyph font HANDLE.
; Return:     Nothing.

NCDrawGlyphText proc uses xbx xdi hDC:HDC, pRect:POINTER, dGlyph:DWORD, dColor:COLORREF, \
                      hFont:HFONT
  local hOldFont:HFONT, dOldMode:DWORD, pText:POINTER

  mov eax, dGlyph
  .if eax == NCG_MINIMIZE
    lea xax, wchNCMinimize
  .elseif eax == NCG_MAXIMIZE
    lea xax, wchNCMaximize
  .elseif eax == NCG_RESTORE
    lea xax, wchNCRestore
  .elseif eax == NCG_HELP
    lea xax, wchNCHelp
  .else
    lea xax, wchNCClose
  .endif
  mov pText, xax

  m2z hOldFont
  .if hFont != 0                                        ;Without a font the DC keeps its own
    invoke SelectObject, hDC, hFont
    mov hOldFont, xax
  .endif
  invoke SetBkMode, hDC, TRANSPARENT
  mov dOldMode, eax
  invoke SetTextColor, hDC, dColor
  invoke DrawTextW, hDC, pText, 1, pRect, \
                    DT_CENTER or DT_VCENTER or DT_SINGLELINE or DT_NOCLIP or DT_NOPREFIX
  invoke SetBkMode, hDC, dOldMode
  .if hOldFont != 0
    invoke SelectObject, hDC, hOldFont
  .endif
  ret
NCDrawGlyphText endp

; --------------------------------------------------------------------------------------------------
NCDrawGlyph proc uses xbx xdi hDC:HDC, pRect:POINTER, dGlyph:DWORD, dColor:COLORREF, dSize:DWORD
  local hPen:HPEN, hOldPen:HPEN, hOldBrush:HBRUSH, dCX:DWORD, dCY:DWORD, dHalf:DWORD
  local dPenWidth:DWORD, dX1:DWORD, dY1:DWORD, dX2:DWORD, dY2:DWORD

  mov xdi, pRect
  mov eax, [xdi].RECT.right
  sub eax, [xdi].RECT.left
  .if sdword ptr eax <= 0
    ret
  .endif

  ;Center of the button
  mov eax, [xdi].RECT.left
  add eax, [xdi].RECT.right
  sar eax, 1
  mov dCX, eax
  mov eax, [xdi].RECT.top
  add eax, [xdi].RECT.bottom
  sar eax, 1
  mov dCY, eax
  mov eax, dSize
  sar eax, 1
  mov dHalf, eax

  ;Pen width scales with the glyph size
  mov eax, dSize
  sar eax, 3
  .if eax == 0
    mov eax, 1
  .endif
  mov dPenWidth, eax

  invoke CreatePen, PS_SOLID, dPenWidth, dColor
  mov hPen, xax
  invoke SelectObject, hDC, xax
  mov hOldPen, xax
  invoke GetStockObject, NULL_BRUSH
  invoke SelectObject, hDC, xax
  mov hOldBrush, xax

  mov eax, dGlyph
  .if eax == NCG_MINIMIZE
    mov eax, dCX
    sub eax, dHalf
    mov dX1, eax
    mov eax, dCX
    add eax, dHalf
    mov dX2, eax
    invoke MoveToEx, hDC, dX1, dCY, NULL
    invoke LineTo, hDC, dX2, dCY

  .elseif eax == NCG_MAXIMIZE
    mov eax, dCX
    sub eax, dHalf
    mov dX1, eax
    mov eax, dCY
    sub eax, dHalf
    mov dY1, eax
    mov eax, dCX
    add eax, dHalf
    mov dX2, eax
    mov eax, dCY
    add eax, dHalf
    mov dY2, eax
    invoke Rectangle, hDC, dX1, dY1, dX2, dY2

  .elseif eax == NCG_RESTORE
    ;Rear rectangle
    mov eax, dCX
    sub eax, dHalf
    add eax, dPenWidth
    add eax, dPenWidth
    mov dX1, eax
    mov eax, dCY
    sub eax, dHalf
    mov dY1, eax
    mov eax, dCX
    add eax, dHalf
    mov dX2, eax
    mov eax, dCY
    add eax, dHalf
    sub eax, dPenWidth
    sub eax, dPenWidth
    mov dY2, eax
    invoke Rectangle, hDC, dX1, dY1, dX2, dY2
    ;Front rectangle
    mov eax, dCX
    sub eax, dHalf
    mov dX1, eax
    mov eax, dCY
    sub eax, dHalf
    add eax, dPenWidth
    add eax, dPenWidth
    mov dY1, eax
    mov eax, dCX
    add eax, dHalf
    sub eax, dPenWidth
    sub eax, dPenWidth
    mov dX2, eax
    mov eax, dCY
    add eax, dHalf
    mov dY2, eax
    invoke Rectangle, hDC, dX1, dY1, dX2, dY2

  .elseif eax == NCG_CLOSE
    mov eax, dCX
    sub eax, dHalf
    mov dX1, eax
    mov eax, dCY
    sub eax, dHalf
    mov dY1, eax
    mov eax, dCX
    add eax, dHalf
    inc eax
    mov dX2, eax
    mov eax, dCY
    add eax, dHalf
    inc eax
    mov dY2, eax
    invoke MoveToEx, hDC, dX1, dY1, NULL
    invoke LineTo, hDC, dX2, dY2
    mov eax, dY2
    dec eax
    mov dY2, eax
    invoke MoveToEx, hDC, dX1, dY2, NULL
    mov eax, dY1
    dec eax
    mov dY1, eax
    invoke LineTo, hDC, dX2, dY1
  .endif

  invoke SelectObject, hDC, hOldBrush
  invoke SelectObject, hDC, hOldPen
  invoke DeleteObject, hPen
  ret
NCDrawGlyph endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCApplyFlashState
; Purpose:    Set the alternate color flag of a window from the bit the flashing pattern has
;             reached.
; Arguments:  Arg1: -> Window object.
; Return:     eax = TRUE if the state changed and the frame has to be repainted.
; Note:       The pattern is read from the left: the highest of the used bits is step 0, so a
;             pattern written as 1000b plays as 1, 0, 0, 0 and not backwards.

NCApplyFlashState proc uses xbx pWindow:POINTER
  local dBit:DWORD, dWas:DWORD

  mov xbx, pWindow
  mov ecx, [xbx].$Obj(Window).dNCFlashBits
  .if ecx == 0
    xor eax, eax                                        ;Not flashing, nothing to apply
    ret
  .endif
  dec ecx
  sub ecx, [xbx].$Obj(Window).dNCFlashPos
  mov eax, [xbx].$Obj(Window).dNCFlashPattern
  shr eax, cl
  and eax, 1
  mov dBit, eax

  ;A repaint is only worth its price where the pattern really changes the state. A run of equal
  ;bits, which is what makes a long rest or a wide flash, costs nothing at all.
  xor eax, eax
  .ifBitSet [xbx].$Obj(Window).dNCState, NCS_ALT_COLORS
    mov eax, 1
  .endif
  mov dWas, eax
  mov eax, dBit
  .if eax == dWas
    xor eax, eax
  .else
    .if eax != 0
      or [xbx].$Obj(Window).dNCState, NCS_ALT_COLORS
    .else
      and [xbx].$Obj(Window).dNCState, not NCS_ALT_COLORS
    .endif
    mov eax, TRUE
  .endif
  ret
NCApplyFlashState endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCFlashProc
; Purpose:    TIMERPROC callback used by Window.SetNCFlash. It advances the flashing pattern by one
;             step and repaints the frame if that step changed the color set. A callback is used
;             instead of a WM_TIMER event, so that descendant objects can handle WM_TIMER without
;             any forwarding.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: Message ID (WM_TIMER).
;             Arg3: Timer ID.
;             Arg4: Tick count.
; Return:     Nothing.

NCFlashProc proc uses xsi hWnd:HWND, uMsg:DWORD, dEventID:DWORD, dTime:DWORD
  invoke SendMessage, hWnd, WM_GETOBJECTINSTANCE, 0, 0
  .if xax != NULL
    mov xsi, xax
    ;Next step. The pattern starts again from its first bit when the last one was played.
    mov eax, [xsi].$Obj(Window).dNCFlashPos
    inc eax
    .if eax >= [xsi].$Obj(Window).dNCFlashBits
      xor eax, eax
    .endif
    mov [xsi].$Obj(Window).dNCFlashPos, eax
    invoke NCApplyFlashState, xsi
    .if eax != FALSE
      OCall xsi::Window.UpdateNC
    .endif
  .endif
  ret
NCFlashProc endp

; --------------------------------------------------------------------------------------------------
; Procedure:  NCExecuteItem
; Purpose:    Execute the system command of a caption button.
; Arguments:  Arg1: Window HANDLE.
;             Arg2: Hit test code (HTCLOSE, HTMINBUTTON, HTMAXBUTTON or HTHELP).
; Return:     Nothing.

NCExecuteItem proc hWnd:HWND, dItem:DWORD
  mov eax, dItem
  .if eax == HTCLOSE
    invoke PostMessage, hWnd, WM_SYSCOMMAND, SC_CLOSE, 0
  .elseif eax == HTMINBUTTON
    invoke PostMessage, hWnd, WM_SYSCOMMAND, SC_MINIMIZE, 0
  .elseif eax == HTMAXBUTTON
    invoke IsZoomed, hWnd
    .if eax != FALSE
      invoke PostMessage, hWnd, WM_SYSCOMMAND, SC_RESTORE, 0
    .else
      invoke PostMessage, hWnd, WM_SYSCOMMAND, SC_MAXIMIZE, 0
    .endif
  .elseif eax == HTHELP
    ;Help mode: the cursor gets its question mark and the next click sends WM_HELP to the
    ;window under it. This is what the OS does with its own help button.
    invoke PostMessage, hWnd, WM_SYSCOMMAND, SC_CONTEXTHELP, 0
  .endif
  ret
NCExecuteItem endp

; --------------------------------------------------------------------------------------------------
; Method:     Window.SetNCTheme
; Purpose:    Install (or remove) a non client theme and recalculate the window frame.
; Arguments:  Arg1: -> NC_THEME structure or NULL to restore the standard OS frame.
; Return:     Nothing.
; Note:       Removing a theme is not simply the opposite of installing one. While the custom
;             frame was active, WM_NCACTIVATE was answered with TRUE without calling
;             DefWindowProc, so the internal activation state of the standard frame stayed
;             untouched. If the theme is removed without resynchronizing it, the OS paints the
;             caption in the wrong state or doesn't paint it at all, and the window looks as if
;             it had lost its WS_CAPTION / WS_THICKFRAME styles.
;             The window styles themselves are never modified by this object. A theme must not be
;             installed by removing WS_CAPTION or WS_THICKFRAME, they are needed for the sizing
;             and snapping logic of the OS.

Method Window.SetNCTheme, uses xbx xsi, pTheme:PNC_THEME
  local dActive:DWORD, dWasEnabled:DWORD, dIsEnabled:DWORD, dStyle:DWORD, Margins:RECT

  SetObject xsi
  invoke NCIsEnabled, [xsi].hWnd, [xsi].pNCTheme
  mov dWasEnabled, eax                                  ;State before this call
  invoke NCIsEnabled, [xsi].hWnd, pTheme
  mov dIsEnabled, eax                                   ;State after this call

  ;--- Release what the previous theme may still hold -------------------------------------------
  .ifBitSet [xsi].dNCState, NCS_CAPTURED
    invoke ReleaseCapture
  .endif
  .if [xsi].hWnd != 0
    invoke KillTimer, [xsi].hWnd, IDT__NCFLASH_         ;Stop a running frame flashing
  .endif
  m2z [xsi].dNCFlashBits
  m2z [xsi].dNCFlashPos
  m2z [xsi].dNCHotItem
  m2z [xsi].dNCPushedItem
  and [xsi].dNCState, not (NCS_ACTIVE or NCS_ALT_COLORS or NCS_CAPTURED or NCS_TRACKING)

  ;--- Save the original styles and frame margins before the frame is taken over ----------------
  .if [xsi].hWnd != 0
    .if dIsEnabled != FALSE && dWasEnabled == FALSE
      invoke GetWindowLongPtr, [xsi].hWnd, GWL_STYLE
      mov [xsi].dNCSaveStyle, eax
      invoke GetWindowLongPtr, [xsi].hWnd, GWL_EXSTYLE
      mov [xsi].dNCSaveExStyle, eax
      ;The margins must be measured while the window still owns the standard frame. They are
      ;only kept if the theme asks for the size compensation, otherwise the removal would grow
      ;the window by margins that were never applied.
      m2z [xsi].NCMargin.left
      m2z [xsi].NCMargin.top
      m2z [xsi].NCMargin.right
      m2z [xsi].NCMargin.bottom
      mov xbx, pTheme
      .ifBitSet [xbx].NC_THEME.dFlags, NCF_KEEP_SIZE
        invoke NCGetFrameMargins, [xsi].hWnd, addr Margins
        m2m [xsi].NCMargin.left, Margins.left, eax
        m2m [xsi].NCMargin.top, Margins.top, eax
        m2m [xsi].NCMargin.right, Margins.right, eax
        m2m [xsi].NCMargin.bottom, Margins.bottom, eax
      .endif
    .endif
  .endif

  m2m [xsi].pNCTheme, pTheme, xax

  .if [xsi].hWnd != 0
    ;--- Activation state -----------------------------------------------------------------------
    ; GetActiveWindow only knows top level windows, it never returns a child. An MDI child is
    ; active while it is the active child of its MDI client and the frame is active. Without
    ; this the first MDI child stayed inactive: its WM_MDIACTIVATE arrives during the creation,
    ; before the theme is installed, and this call cleared the state again. Only the next
    ; activation switch between two children set it. For a child window outside MDI, the
    ; parent answers WM_MDIGETACTIVE with zero and the state stays inactive.
    m2z dActive
    invoke GetWindowLongPtr, [xsi].hWnd, GWL_STYLE
    and eax, WS_CHILD
    .if eax != 0
      invoke GetParent, [xsi].hWnd
      .if xax != NULL
        invoke SendMessage, xax, WM_MDIGETACTIVE, 0, 0
        .if xax == [xsi].hWnd
          invoke GetAncestor, [xsi].hWnd, GA_ROOT
          mov xbx, xax                                  ;Frame window
          invoke GetActiveWindow
          .if xax == xbx
            mov dActive, TRUE
          .endif
        .endif
      .endif
    .else
      invoke GetActiveWindow
      .if xax == [xsi].hWnd
        mov dActive, TRUE
      .endif
    .endif

    .if dIsEnabled != FALSE
      ;The object paints the frame from now on.
      .if dActive != FALSE
        or [xsi].dNCState, NCS_ACTIVE
      .endif
      mov xbx, pTheme
      ;--- Rounded corners of the DWM (Windows 11) ------------------------------------------------
      ;The rectangular window region itself is applied by OnWindowPosChanged, because the theme
      ;engine sets its own rounded region again after every frame change.
      .ifBitSet [xbx].NC_THEME.dFlags, NCF_SQUARE_CORNERS
        invoke NCSetCornerPreference, [xsi].hWnd, DWMWCP_DONOTROUND
      ; A theme that does not ask for square corners has to give the window region of the
      ; previous theme back, otherwise the window keeps the square corners and the missing
      ; drop shadow although the new theme never asked for them. The cached region size is
      ; cleared with it, so that a later theme with NCF_SQUARE_CORNERS gets its region even
      ; at an unchanged window size.
      .else
        mov eax, [xsi].dNCRgnWidth
        or eax, [xsi].dNCRgnHeight
        .if eax != 0
          or [xsi].dNCState, NCS_RGN_BUSY
          invoke SetWindowRgn, [xsi].hWnd, NULL, TRUE
          and [xsi].dNCState, not NCS_RGN_BUSY
          m2z [xsi].dNCRgnWidth
          m2z [xsi].dNCRgnHeight
        .endif
        invoke NCSetCornerPreference, [xsi].hWnd, DWMWCP_DEFAULT
      .endif
      ;--- Keep the visible window size -----------------------------------------------------------
      ; The window rectangle is deliberately left alone. Shrinking it would move the visible
      ; frame onto the window rectangle while DefWindowProc keeps reserving its own frame
      ; inside it, which pushes client area and menu bar SM_CXSIZEFRAME + SM_CXPADDEDBORDER
      ; pixels inside the custom border. The margins are used as frame inset instead and the
      ; window region clips them away.

    .elseif dWasEnabled != FALSE
      ;--- Leaving the custom frame ---------------------------------------------------------------
      ; The window rectangle was never shrunk, so there is nothing to give back. Only the
      ; margins are forgotten, the frame inset disappears with them and the window region is
      ; released right below.
      m2z [xsi].NCMargin.left
      m2z [xsi].NCMargin.top
      m2z [xsi].NCMargin.right
      m2z [xsi].NCMargin.bottom

      ;Give the window region back to the system and reset the corner rounding
      or [xsi].dNCState, NCS_RGN_BUSY
      invoke SetWindowRgn, [xsi].hWnd, NULL, TRUE
      and [xsi].dNCState, not NCS_RGN_BUSY
      m2z [xsi].dNCRgnWidth
      m2z [xsi].dNCRgnHeight
      invoke NCSetCornerPreference, [xsi].hWnd, DWMWCP_DEFAULT

      ;Put the window back on the themed non client rendering. Without this call the window keeps
      ;the legacy frame of DefWindowProc, even if all styles are correct.
      invoke NCRestoreSystemFrame, [xsi].hWnd

      ;The styles are written back from the saved copy, so that the window is in exactly the same
      ;state as before the theme was installed, whatever happened in between.
      mov eax, [xsi].dNCSaveStyle
      .if eax != 0
        ;WS_CAPTION is cleared for one frame cycle. Writing the same style value back is NOT
        ;enough: the window manager rebuilds the frame of a window that painted its own non
        ;client area only if the style really changed.
        mov edx, eax
        and edx, not WS_CAPTION
        mov dStyle, edx
        invoke SetWindowLongPtr, [xsi].hWnd, GWL_STYLE, dStyle
        ; SWP_NOREDRAW or SWP_NOCOPYBITS. For the duration of this call the window has
        ;           no caption and no menu band, so its client area covers nearly the whole
        ;           window rectangle. A paint or a bit copy in that state puts the client
        ;           content at the top left corner of the window, where it stays when the
        ;           styles are written back, because the OS considers those bits valid. Nothing
        ;           has to be painted here anyway, the style is restored immediately afterwards
        ;           and RecalcFrame repaints everything. Undo: remove the 2 added flags.
        invoke SetWindowPos, [xsi].hWnd, 0, 0, 0, 0, 0, \
                             SWP_NOMOVE or SWP_NOSIZE or SWP_NOZORDER or SWP_NOACTIVATE or \
                             SWP_NOOWNERZORDER or SWP_FRAMECHANGED or SWP_NOREDRAW or \
                             SWP_NOCOPYBITS
        ;Restore the original styles
        invoke SetWindowLongPtr, [xsi].hWnd, GWL_EXSTYLE, [xsi].dNCSaveExStyle
        invoke SetWindowLongPtr, [xsi].hWnd, GWL_STYLE, [xsi].dNCSaveStyle
      .endif
      ;Resynchronize the activation state of the standard frame (see Note)
      OCall xsi.DefProc, WM_NCACTIVATE, dActive, 0
    .endif

    OCall xsi.RecalcFrame

    ; Erase and repaint the client area completely, in both directions of the switch.
    ; Installing or removing a theme moves the client area inside the window rectangle
    ; without changing its size, and every step on the way is allowed to preserve client
    ; bits. One invalidation at the end makes the result independent of what the OS decided
    ; to keep in between. A theme switch is rare, the full repaint costs nothing.
    ; No UpdateWindow here: it would force the WM_PAINT while the frame change is still in
    ; progress and validate the region afterwards, so a paint made with metrics that are not
    ; settled yet would have the last word. The message loop paints with the final metrics.
    invoke InvalidateRect, [xsi].hWnd, NULL, TRUE
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.SetNCFlash
; Purpose:    Switch the frame flashing on or off and define what it plays.
; Arguments:  Arg1: Duration of one step in ms. Zero stops the flashing.
;             Arg2: Pattern, a binary sequence of up to 32 steps. A zero bit selects the normal
;                   color set of the window state, a one bit the alternate one (ClrAlternate).
;             Arg3: Number of bits of the pattern that are in use, 1 to NC_FLASH_MAX_BITS.
; Return:     Nothing.
; Note:       The pattern is read from the left, so it plays as it is written: SetNCFlash with
;             1000b and 4 bits gives one step of alternate colors and three steps of rest, and
;             with 10b and 2 bits the even blinking of the previous versions. NCFP_xxx hold a few
;             ready made sequences with their bit count.
;             The bit count cannot be derived from the pattern, because leading zeros are part of
;             the sequence: 0001b and 1b are the same number and a different rhythm.
;             The first step is shown immediately, the timer continues with the second one.

Method Window.SetNCFlash, uses xsi, dPeriod:DWORD, dPattern:DWORD, dBitCount:DWORD
  SetObject xsi
  .if [xsi].hWnd != 0
    .if dPeriod == 0
      invoke KillTimer, [xsi].hWnd, IDT__NCFLASH_
      m2z [xsi].dNCFlashBits
      m2z [xsi].dNCFlashPos
      and [xsi].dNCState, not NCS_ALT_COLORS
      OCall xsi.UpdateNC
    .else
      mov eax, dBitCount
      .if eax == 0
        mov eax, 1                                      ;A pattern of one step stays where it is
      .elseif eax > NC_FLASH_MAX_BITS
        mov eax, NC_FLASH_MAX_BITS
      .endif
      mov [xsi].dNCFlashBits, eax
      m2m [xsi].dNCFlashPattern, dPattern, ecx
      m2z [xsi].dNCFlashPos
      invoke NCApplyFlashState, xsi
      .if eax != FALSE
        OCall xsi.UpdateNC
      .endif
      invoke SetTimer, [xsi].hWnd, IDT__NCFLASH_, dPeriod, offset(NCFlashProc)
    .endif
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.RecalcFrame                                ;
; Purpose:    Release the cached caption fonts and let the ancestor rebuild the frame.
; Arguments:  None.
; Return:     Nothing.
; Note:       ; the caption font is a copy of NONCLIENTMETRICS.lfCaptionFont and the
;             glyph font is created for the current caption height. Both change with the visual
;             style and with the DPI, and both were created only once per window, so after a
;             WM_THEMECHANGED or a DPI change the caption was drawn with the font of the
;             previous style. RecalcFrame is the common path of WM_THEMECHANGED, SetNCTheme and
;             of every explicit frame recalculation, and it is never called while resizing, so
;             dropping the fonts here costs nothing. PaintNC recreates them on demand.

Method Window.RecalcFrame, uses xsi
  SetObject xsi
  .if [xsi].hNCFont != 0
    invoke DeleteObject, [xsi].hNCFont
    mov [xsi].hNCFont, 0
  .endif
  .if [xsi].hNCGlyphFont != 0
    invoke DeleteObject, [xsi].hNCGlyphFont
    mov [xsi].hNCGlyphFont, 0
  .endif
  ACall xsi.RecalcFrame
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.UpdateNC
; Purpose:    Repaint the non client area immediately, without invalidating the client area.
;             This is the cheapest way to reflect a state change (hot item, flashing, caption text).
; Arguments:  None.
; Return:     Nothing.

Method Window.UpdateNC, uses xbx xsi
  SetObject xsi
  invoke NCIsEnabled, [xsi].hWnd, [xsi].pNCTheme
  .if eax != FALSE
    invoke IsIconic, [xsi].hWnd
    .if eax == FALSE
      invoke GetWindowDC, [xsi].hWnd
      .if xax != NULL
        mov xbx, xax
        OCall xsi.PaintNC, xbx
        invoke ReleaseDC, [xsi].hWnd, xbx
      .endif
    .endif
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Procedure:  NCPaintButton
; Purpose:    Paint the background and the glyph of a single caption button.
; Arguments:  Arg1: Device context HANDLE.
;             Arg2: -> Window object.
;             Arg3: -> NC_THEME structure.
;             Arg4: -> RECT structure of the button.
;             Arg5: Hit test code of the button.
;             Arg6: Glyph ID.
;             Arg7: Glyph color.
;             Arg8: Glyph size (geometric glyphs only).
;             Arg9: Glyph font HANDLE, NULL = draw the glyph with lines and rectangles.
; Return:     Nothing.

NCPaintButton proc uses xbx xdi xsi hDC:HDC, pWindow:POINTER, pTheme:PNC_THEME, pRect:POINTER, \
                     dItem:DWORD, dGlyph:DWORD, dColor:COLORREF, dSize:DWORD, hGlyphFont:HFONT
  local dBkColor:COLORREF, bFill:DWORD

  mov xsi, pWindow
  mov xbx, pTheme
  mov xdi, pRect
  mov eax, [xdi].RECT.right
  sub eax, [xdi].RECT.left
  .if sdword ptr eax <= 0
    ret
  .endif

  ;Background: pushed has priority over hot
  m2z bFill
  mov eax, dItem
  .if eax == [xsi].$Obj(Window).dNCPushedItem
    m2m dBkColor, [xbx].NC_THEME.dClrBtnPushed, ecx
    mov bFill, TRUE
  .elseif eax == [xsi].$Obj(Window).dNCHotItem
    .if eax == HTCLOSE
      m2m dBkColor, [xbx].NC_THEME.dClrBtnCloseHot, ecx
    .else
      m2m dBkColor, [xbx].NC_THEME.dClrBtnHot, ecx
    .endif
    mov bFill, TRUE
  .endif
  .if bFill != FALSE
    invoke NCFillRect, hDC, pRect, dBkColor
  .endif
  mov eax, dGlyph
  .if eax == NCG_HELP
    ;A question mark is a character, not a symbol: it comes from the caption font of the window
    ;and is drawn even when the theme asks for geometric glyphs, since lines and rectangles
    ;cannot form one.
    mov xax, [xsi].$Obj(Window).hNCFont
    .if xax == 0
      mov xax, hGlyphFont
    .endif
    invoke NCDrawGlyphText, hDC, pRect, dGlyph, dColor, xax
  .elseif hGlyphFont != 0
    invoke NCDrawGlyphText, hDC, pRect, dGlyph, dColor, hGlyphFont
  .else
    invoke NCDrawGlyph, hDC, pRect, dGlyph, dColor, dSize
  .endif
  ret
NCPaintButton endp

; --------------------------------------------------------------------------------------------------
; Method:     Window.PaintNC
; Purpose:    Paint the complete non client area on the supplied window DC.
;             The caption band is rendered in a memory DC to avoid flickering while resizing.
; Arguments:  Arg1: Device context HANDLE, as returned by GetWindowDC.
; Return:     Nothing.

Method Window.PaintNC, uses xbx xdi xsi, hDC:HDC
  local NCM:NC_METRICS, WRect:RECT, Rect:RECT
  local dClrCap1:COLORREF, dClrCap2:COLORREF, dClrTxt:COLORREF, dClrBrd:COLORREF
  local dClrGly:COLORREF
  local hMemDC:HDC, hMemBmp:HBITMAP, hOldBmp:HBITMAP, hOldFont:HFONT, hIcon:HICON
  local NCMetrics:NONCLIENTMETRICS, TextBuffer[MAX_NC_TEXT]:CHR
  local dGlyphSize:DWORD, dItem:DWORD, dFormat:DWORD, dGlyphFont:HFONT
  local CRect:RECT, WOrg:POINT, Pt:POINT, dSavedDC:DWORD
  local TapeRect:RECT, CalcRect:RECT
  local dTapeInset:DWORD, dTapeStripe:DWORD, dTapeCut:DWORD
  local dTapeTextL:DWORD, dTapeTextR:DWORD

  SetObject xsi
  mov xbx, [xsi].pNCTheme
  .if xbx == NULL
    mov eax, FALSE
    ret                                          ;Nothing to paint
  .endif

  ;--- Window rectangle, normalized to window relative coordinates ------------------------------
  invoke GetWindowRect, [xsi].hWnd, addr WRect
  m2m WOrg.x, WRect.left, eax                           ;Origin, needed for the client rectangle
  m2m WOrg.y, WRect.top, eax
  mov eax, WRect.right
  sub eax, WRect.left
  mov WRect.right, eax
  mov eax, WRect.bottom
  sub eax, WRect.top
  mov WRect.bottom, eax
  m2z WRect.left
  m2z WRect.top
  invoke NCCalcMetrics, [xsi].hWnd, xbx, addr WRect, addr NCM, addr [xsi].NCMargin.left

  ;--- Protect the client area -------------------------------------------------------------------
  ;GetWindowDC returns a DC of the WHOLE window, the client area included, and whatever is
  ;painted there stays: the client is not invalidated afterwards and nobody erases it. A single
  ;wrong rectangle in any of the fills below would leave a permanent artifact. Excluding the
  ;client area from the clipping region makes that impossible, whatever the metrics deliver.
  ;The scroll bars of the window are excluded together with it, the OS paints them (OnNcPaint).
  invoke SaveDC, hDC
  mov dSavedDC, eax
  invoke NCGetScrollArea, [xsi].hWnd, addr Rect, addr CRect   ;CRect = client + scroll bars
  mov eax, CRect.right
  .if sdword ptr eax > CRect.left
    mov eax, WOrg.x                                     ;Screen -> window relative
    sub CRect.left, eax
    sub CRect.right, eax
    mov eax, WOrg.y
    sub CRect.top, eax
    sub CRect.bottom, eax
    invoke ExcludeClipRect, hDC, CRect.left, CRect.top, CRect.right, CRect.bottom
  .endif

  ;--- Select the color set ---------------------------------------------------------------------
  ;The three sets of the theme have the same layout, so the state only decides which one is read.
  ;The flashing set has priority: it is in use on every step of the SetNCFlash pattern that
  ;carries a one bit, whatever the activation state of the window is.
  .ifBitSet [xsi].dNCState, NCS_ALT_COLORS
    lea xdi, [xbx].NC_THEME.ClrAlternate
  .else
    .ifBitSet [xsi].dNCState, NCS_ACTIVE
      lea xdi, [xbx].NC_THEME.ClrActive
    .else
      lea xdi, [xbx].NC_THEME.ClrInactive
    .endif
  .endif
  m2m dClrCap1, [xdi].NC_THEME_CLRSET.dClrCaption1, eax
  m2m dClrCap2, [xdi].NC_THEME_CLRSET.dClrCaption2, eax
  m2m dClrTxt,  [xdi].NC_THEME_CLRSET.dClrText, eax
  m2m dClrBrd,  [xdi].NC_THEME_CLRSET.dClrBorder, eax
  m2m dClrGly,  [xdi].NC_THEME_CLRSET.dClrGlyph, eax
  .ifBitClr [xbx].NC_THEME.dFlags, NCF_GRADIENT
    m2m dClrCap2, dClrCap1, eax
  .endif

  ;--- Frame borders, painted directly on the window DC -----------------------------------------
  ;Left border
  m2m Rect.left, NCM.FrameRect.left, eax
  mov eax, NCM.FrameRect.left
  add eax, NCM.dBorder
  mov Rect.right, eax
  mov eax, NCM.FrameRect.top
  add eax, NCM.dCaption
  mov Rect.top, eax
  m2m Rect.bottom, NCM.FrameRect.bottom, eax
  invoke NCFillRect, hDC, addr Rect, dClrBrd
  ;Right border
  mov eax, NCM.FrameRect.right
  sub eax, NCM.dBorder
  mov Rect.left, eax
  m2m Rect.right, NCM.FrameRect.right, eax
  invoke NCFillRect, hDC, addr Rect, dClrBrd
  ;Bottom border and bottom band
  m2m Rect.left, NCM.FrameRect.left, eax
  m2m Rect.right, NCM.FrameRect.right, eax
  mov eax, NCM.FrameRect.bottom
  sub eax, NCM.dBorder
  sub eax, NCM.dBottom
  mov Rect.top, eax
  m2m Rect.bottom, NCM.FrameRect.bottom, eax
  invoke NCFillRect, hDC, addr Rect, dClrBrd
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_BOTTOM_BAND
    mov eax, NCM.FrameRect.left
    add eax, NCM.dBorder
    mov Rect.left, eax
    mov eax, NCM.FrameRect.right
    sub eax, NCM.dBorder
    mov Rect.right, eax
    mov eax, NCM.FrameRect.bottom
    sub eax, NCM.dBorder
    sub eax, NCM.dBottom
    mov Rect.top, eax
    mov eax, NCM.FrameRect.bottom
    sub eax, NCM.dBorder
    mov Rect.bottom, eax
    invoke NCFillRect, hDC, addr Rect, dClrCap2
  .endif

  ;--- Caption band, rendered in a memory DC ----------------------------------------------------
  invoke CreateCompatibleDC, hDC
  mov hMemDC, xax
  .if xax == NULL
    invoke RestoreDC, hDC, dSavedDC
    mov eax, FALSE
    ret
  .endif
  invoke CreateCompatibleBitmap, hDC, NCM.dWidth, NCM.dCaption
  mov hMemBmp, xax
  invoke SelectObject, hMemDC, xax
  mov hOldBmp, xax
  ;Shift the origin, so that all window relative coordinates can be used directly.
  invoke SetWindowOrgEx, hMemDC, NCM.FrameRect.left, NCM.FrameRect.top, NULL

  ;Background
  m2m Rect.left, NCM.FrameRect.left, eax
  m2m Rect.top, NCM.FrameRect.top, eax
  m2m Rect.right, NCM.FrameRect.right, eax
  mov eax, NCM.FrameRect.top
  add eax, NCM.dCaption
  mov Rect.bottom, eax
  invoke NCGradientFill, hMemDC, addr Rect, dClrCap1, dClrCap2
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_HAZARD_STRIPES
    mov eax, NCM.dCaption
    shr eax, 2
    invoke NCHazardStripes, hMemDC, addr Rect, [xbx].NC_THEME.dClrStripe, eax
  .endif

  ;Top border line
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_FLAT_BORDER
    mov eax, NCM.FrameRect.top
    add eax, NCM.dBorder
    mov Rect.bottom, eax
    invoke NCFillRect, hMemDC, addr Rect, dClrBrd
  .endif

  ;--- Caption icon -----------------------------------------------------------------------------
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_SHOW_ICON
    invoke SendMessage, [xsi].hWnd, WM_GETICON, ICON_SMALL2, 0
    .if xax == NULL
      invoke SendMessage, [xsi].hWnd, WM_GETICON, ICON_SMALL, 0
      .if xax == NULL
        invoke SendMessage, [xsi].hWnd, WM_GETICON, ICON_BIG, 0
        .if xax == NULL
          invoke GetClassLongPtr, [xsi].hWnd, GCLP_HICONSM
        .endif
      .endif
    .endif
    mov hIcon, xax
    .if xax != NULL
      invoke DrawIconEx, hMemDC, NCM.IconRect.left, NCM.IconRect.top, hIcon, \
                         NCM.dIcon, NCM.dIcon, 0, NULL, DI_NORMAL
    .endif
  .endif

  ;--- Caption text -----------------------------------------------------------------------------
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_SHOW_TEXT
    invoke GetWindowText, [xsi].hWnd, addr TextBuffer, MAX_NC_TEXT
    .if eax != 0
      ;Select the caption font
      mov xax, [xbx].NC_THEME.hFont
      .if xax == NULL
        .if [xsi].hNCFont == 0
          mov NCMetrics.cbSize, sizeof(NONCLIENTMETRICS)
          invoke SystemParametersInfo, SPI_GETNONCLIENTMETRICS, sizeof(NONCLIENTMETRICS), \
                                       addr NCMetrics, 0
          .if eax != FALSE
            invoke CreateFontIndirect, addr NCMetrics.lfCaptionFont
          .else
            invoke GetStockObject, DEFAULT_GUI_FONT
          .endif
          mov [xsi].hNCFont, xax
        .endif
        mov xax, [xsi].hNCFont
      .endif
      invoke SelectObject, hMemDC, xax
      mov hOldFont, xax

      invoke SetBkMode, hMemDC, TRANSPARENT
      invoke SetTextColor, hMemDC, dClrTxt
      mov dFormat, DT_SINGLELINE or DT_VCENTER or DT_END_ELLIPSIS or DT_NOPREFIX
      .ifBitSet [xbx].NC_THEME.dFlags, NCF_CENTER_TEXT
        or dFormat, DT_CENTER
      .else
        or dFormat, DT_LEFT
      .endif
      ; Ribbon beside the caption text, hazard tape (NCF_CAPTION_TAPE) or chevrons pointing away
      ; from the title (NCF_CAPTION_CHEVRON). The text is measured first, then the two areas that
      ; stay free left and right of it are patterned with dClrStripe. The ribbon lies inside the
      ; caption band, not over the whole band: a quarter of the caption height stays free above
      ; and below it, so it reads as applied to the caption instead of replacing it. The title
      ; keeps the plain caption background and stays readable, which is what NCF_HAZARD_STRIPES
      ; over the whole caption cannot do.
      ; Nothing is filled underneath. The stripes and the chevrons are drawn straight onto the
      ; caption background that was painted above, so the space between them IS that background,
      ; flat color or gradient, and it follows every change of it without a second thought: the
      ; inactive window, the flashing phases of SetNCFlash, a theme switch. A base color of its
      ; own would have to be chosen per state and per phase to stay in step, and it would still
      ; be visible as a band inside a gradient.
      .ifBitSet [xbx].NC_THEME.dFlags, NCF_CAPTION_TAPE or NCF_CAPTION_CHEVRON
        m2m CalcRect.left, NCM.CaptionRect.left, eax
        m2m CalcRect.top, NCM.CaptionRect.top, eax
        m2m CalcRect.right, NCM.CaptionRect.right, eax
        m2m CalcRect.bottom, NCM.CaptionRect.bottom, eax
        invoke DrawText, hMemDC, addr TextBuffer, -1, addr CalcRect, \
                         DT_SINGLELINE or DT_NOPREFIX or DT_CALCRECT
        ;Vertical extent of the ribbon
        mov eax, NCM.dCaption
        sar eax, 2
        .if eax < 2
          mov eax, 2
        .endif
        mov dTapeInset, eax
        mov eax, NCM.FrameRect.top
        add eax, dTapeInset
        mov TapeRect.top, eax
        mov eax, NCM.FrameRect.top
        add eax, NCM.dCaption
        sub eax, dTapeInset
        mov TapeRect.bottom, eax
        ;Pattern width, a thin ribbon needs thin stripes and thin chevron arms
        mov eax, NCM.dCaption
        sar eax, 3
        .if eax < 3
          mov eax, 3
        .endif
        mov dTapeStripe, eax
        ;Horizontal extent of the text, it depends on the alignment. Without NCF_CENTER_TEXT the
        ;text sits at the left end of CaptionRect and only the right segment remains.
        mov eax, CalcRect.right
        sub eax, CalcRect.left
        mov dTapeCut, eax                               ;Text width
        .ifBitSet [xbx].NC_THEME.dFlags, NCF_CENTER_TEXT
          mov eax, NCM.CaptionRect.left
          add eax, NCM.CaptionRect.right
          sar eax, 1
          mov ecx, dTapeCut
          sar ecx, 1
          sub eax, ecx
        .else
          mov eax, NCM.CaptionRect.left
        .endif
        mov dTapeTextL, eax
        add eax, dTapeCut
        mov dTapeTextR, eax
        ;Left segment, from the icon to the text
        m2m TapeRect.left, NCM.CaptionRect.left, eax
        mov eax, dTapeTextL
        sub eax, NCM.dPadding
        sub eax, NCM.dPadding
        mov TapeRect.right, eax
        sub eax, TapeRect.left
        .if sdword ptr eax > 6
          ;The chevrons of the left segment point to the left, away from the title
          .ifBitSet [xbx].NC_THEME.dFlags, NCF_CAPTION_CHEVRON
            invoke NCChevrons, hMemDC, addr TapeRect, [xbx].NC_THEME.dClrStripe, dTapeStripe, TRUE
          .else
            invoke NCHazardStripes, hMemDC, addr TapeRect, [xbx].NC_THEME.dClrStripe, dTapeStripe
          .endif
        .endif
        ;Right segment, from the text to the buttons
        mov eax, dTapeTextR
        add eax, NCM.dPadding
        add eax, NCM.dPadding
        mov TapeRect.left, eax
        m2m TapeRect.right, NCM.CaptionRect.right, ecx
        mov eax, TapeRect.right
        sub eax, TapeRect.left
        .if sdword ptr eax > 6
          ;and those of the right segment to the right
          .ifBitSet [xbx].NC_THEME.dFlags, NCF_CAPTION_CHEVRON
            invoke NCChevrons, hMemDC, addr TapeRect, [xbx].NC_THEME.dClrStripe, dTapeStripe, FALSE
          .else
            invoke NCHazardStripes, hMemDC, addr TapeRect, [xbx].NC_THEME.dClrStripe, dTapeStripe
          .endif
        .endif
        invoke SetBkMode, hMemDC, TRANSPARENT
        invoke SetTextColor, hMemDC, dClrTxt
      .endif
      invoke DrawText, hMemDC, addr TextBuffer, -1, addr NCM.CaptionRect, dFormat
      invoke SelectObject, hMemDC, hOldFont
    .endif
  .endif

  ;--- Caption buttons --------------------------------------------------------------------------
  mov eax, NCM.dCaption
  sar eax, 2
  .if eax < 6
    mov eax, 6
  .endif
  .if eax > 14
    mov eax, 14
  .endif
  mov dGlyphSize, eax

  ;Glyph font of the OS, created once per window
  m2z dGlyphFont
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_MDL2_GLYPHS
    .if [xsi].hNCGlyphFont == 0
      invoke NCCreateGlyphFont, NCM.dCaption
      mov [xsi].hNCGlyphFont, xax
    .endif
    m2m dGlyphFont, [xsi].hNCGlyphFont, xax
  .endif

  .ifBitSet [xbx].NC_THEME.dFlags, NCF_BTN_HELP
    invoke NCPaintButton, hMemDC, xsi, xbx, addr NCM.HelpRect, HTHELP, NCG_HELP, \
                          dClrGly, dGlyphSize, dGlyphFont
  .endif
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_BTN_MINIMIZE
    invoke NCPaintButton, hMemDC, xsi, xbx, addr NCM.MinRect, HTMINBUTTON, NCG_MINIMIZE, \
                          dClrGly, dGlyphSize, dGlyphFont
  .endif
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_BTN_MAXIMIZE
    invoke IsZoomed, [xsi].hWnd
    .if eax != FALSE
      mov dItem, NCG_RESTORE
    .else
      mov dItem, NCG_MAXIMIZE
    .endif
    invoke NCPaintButton, hMemDC, xsi, xbx, addr NCM.MaxRect, HTMAXBUTTON, dItem, \
                          dClrGly, dGlyphSize, dGlyphFont
  .endif
  .ifBitSet [xbx].NC_THEME.dFlags, NCF_BTN_CLOSE
    invoke NCPaintButton, hMemDC, xsi, xbx, addr NCM.CloseRect, HTCLOSE, NCG_CLOSE, \
                          dClrGly, dGlyphSize, dGlyphFont
  .endif

  ;--- Transfer the caption band ----------------------------------------------------------------
  invoke BitBlt, hDC, NCM.FrameRect.left, NCM.FrameRect.top, NCM.dWidth, NCM.dCaption, \
                 hMemDC, NCM.FrameRect.left, NCM.FrameRect.top, SRCCOPY
  invoke SelectObject, hMemDC, hOldBmp
  invoke DeleteObject, hMemBmp
  invoke DeleteDC, hMemDC

  ;--- Frame around the caption ------------------------------------------------------------------
  ; The caption band spans the full width of the visible frame, so the border columns of
  ; its own rows are painted in the caption color and the frame would be a U instead of a
  ; rectangle. The three missing pieces are painted here, AFTER the caption has been
  ; blitted, otherwise the blit would cover them again: the line above the caption and the
  ; two columns beside it. Everything below the caption is painted further up, directly on
  ; the window DC.
  mov eax, NCM.dBorder
  .if sdword ptr eax > 0
    ;Line above the caption
    m2m Rect.left, NCM.FrameRect.left, eax
    m2m Rect.right, NCM.FrameRect.right, eax
    m2m Rect.top, NCM.FrameRect.top, eax
    mov eax, NCM.FrameRect.top
    add eax, NCM.dBorder
    mov Rect.bottom, eax
    invoke NCFillRect, hDC, addr Rect, dClrBrd
    ;Left and right column beside the caption band
    mov eax, NCM.FrameRect.top
    add eax, NCM.dCaption
    mov Rect.bottom, eax
    m2m Rect.left, NCM.FrameRect.left, eax
    mov eax, NCM.FrameRect.left
    add eax, NCM.dBorder
    mov Rect.right, eax
    invoke NCFillRect, hDC, addr Rect, dClrBrd
    mov eax, NCM.FrameRect.right
    sub eax, NCM.dBorder
    mov Rect.left, eax
    m2m Rect.right, NCM.FrameRect.right, eax
    invoke NCFillRect, hDC, addr Rect, dClrBrd
  .endif

  ;--- Strips beside the menu band ---------------------------------------------------------------
  invoke NCKeepsMenu, [xsi].hWnd, xbx
  .if eax != FALSE
    invoke NCFillMenuGaps, [xsi].hWnd, hDC, addr NCM
  .endif

  invoke RestoreDC, hDC, dSavedDC
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnNcCalcSize
; Purpose:    Event procedure for WM_NCCALCSIZE message. It defines the size of the client area,
;             that is the window rectangle reduced by the custom frame metrics.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter.
; Return:     eax = Zero if handled.

Method Window.OnNcCalcSize, uses xbx xdi xsi, wParam:WPARAM, lParam:LPARAM
  local NCM:NC_METRICS, dStdTop:DWORD, dStdSide:DWORD, dStdBottom:DWORD

  SetObject xsi
  invoke NCIsEnabled, [xsi].hWnd, [xsi].pNCTheme
  .if eax == FALSE
    OCall xsi.DefProc, WM_NCCALCSIZE, wParam, lParam
  .else
    mov xbx, [xsi].pNCTheme
    mov xdi, lParam                                     ;The first member is always the window RECT
    ;The metrics must be calculated before the rectangle is modified
    invoke NCCalcMetrics, [xsi].hWnd, xbx, xdi, addr NCM, addr [xsi].NCMargin.left

    invoke NCKeepsMenu, [xsi].hWnd, xbx
    .if eax != FALSE
      ;Let the OS reserve frame, caption AND menu bar, then correct the difference between the
      ;system metrics and the theme metrics.
      ;The menu band itself cannot be moved: DefWindowProc positions it from the window
      ;rectangle and its own frame metrics, not from the rectangle it receives here. It
      ;therefore stays SM_CXSIZEFRAME - dBorder pixels away from the custom border. The strips
      ;that remain free beside it are filled by NCFillMenuGaps while painting.
      OCall xsi.DefProc, WM_NCCALCSIZE, wParam, lParam
      invoke NCGetStdInsets, addr dStdTop, addr dStdSide, addr dStdBottom
      ;The correction is the difference between the wanted inset and the one DefWindowProc just
      ;applied. dOffsetX/dOffsetY are part of the wanted inset: a maximized window rectangle is
      ;inflated by the sizing frame and the theme geometry is measured from the VISIBLE frame,
      ;that is from FrameRect. Without them the client area and the menu band sit dOffsetY
      ;pixels above the lower edge of the painted caption.
      mov eax, NCM.dOffsetY
      add eax, NCM.dCaption
      sub eax, dStdTop
      add [xdi].RECT.top, eax
      mov eax, NCM.dOffsetX
      add eax, NCM.dBorder
      sub eax, dStdSide
      add [xdi].RECT.left, eax
      sub [xdi].RECT.right, eax
      mov eax, NCM.dOffsetB                           ;Bottom inset
      add eax, NCM.dBorder
      add eax, NCM.dBottom
      sub eax, dStdBottom                             ;Vertical, not horizontal
      sub [xdi].RECT.bottom, eax
    .else
      ;Left and right
      mov eax, NCM.dOffsetX
      add eax, NCM.dBorder
      add [xdi].RECT.left, eax
      sub [xdi].RECT.right, eax
      ;Top, the caption includes the upper border
      mov eax, NCM.dOffsetY
      add eax, NCM.dCaption
      add [xdi].RECT.top, eax
      ;Bottom, the band is part of the frame
      mov eax, NCM.dOffsetB                           ;Bottom inset
      add eax, NCM.dBorder
      add eax, NCM.dBottom
      sub [xdi].RECT.bottom, eax
      ;Scroll bars. DefWindowProc reserves them in the branch above, here it is not involved.
      invoke NCReserveScrollBars, [xsi].hWnd, xdi
    .endif

    ;--- Valid client bits ------------------------------------------------------------------------
    ; With wParam = TRUE the OS copies "valid" client bits from rgrc[2] (source) to rgrc[1]
    ; (destination) and does not repaint what it copied. Leaving both members as they come in
    ; is wrong: they still hold the OLD WINDOW rectangle and the OLD CLIENT rectangle, so the
    ; copy moves the client content to the top left corner of the window rectangle. The child
    ; windows are covered by that copy and count as valid, so they are not repainted and keep
    ; the shifted content, offset by exactly the frame size. Seen in an MDI frame: after the
    ; menu switch of the first child (a frame change without size change, where WVR_REDRAW
    ; has no effect) and during resizing; a relayout plus repaint of the children (moving a
    ; splitter) repaired it. Returning WVR_REDRAW does not prevent the copy on current systems.
    ; Remedy: WVR_VALIDRECTS with destination = source = the same 1 pixel rectangle at the
    ; origin of the NEW client area. The copy degenerates to one pixel copied onto itself and
    ; everything else counts as invalid, the children included, so all of it is repainted.
    ; With wParam = FALSE the return value must be zero, and the frame metrics change in that
    ; message too: the client area keeps its size but moves inside the window rectangle, so
    ; neither CS_HREDRAW nor CS_VREDRAW fires. The client is therefore invalidated by hand.
    .if wParam != FALSE
      mov eax, [xdi].RECT.left                          ;rgrc[0] = new client rectangle
      mov ecx, [xdi].RECT.top
      mov [xdi + sizeof RECT].RECT.left, eax            ;rgrc[1] = destination
      mov [xdi + 2*sizeof RECT].RECT.left, eax          ;rgrc[2] = source
      mov [xdi + sizeof RECT].RECT.top, ecx
      mov [xdi + 2*sizeof RECT].RECT.top, ecx
      inc eax
      inc ecx
      mov [xdi + sizeof RECT].RECT.right, eax
      mov [xdi + 2*sizeof RECT].RECT.right, eax
      mov [xdi + sizeof RECT].RECT.bottom, ecx
      mov [xdi + 2*sizeof RECT].RECT.bottom, ecx
      mov eax, WVR_VALIDRECTS
    .else
      invoke InvalidateRect, [xsi].hWnd, NULL, TRUE
      xor eax, eax
    .endif
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnNcPaint
; Purpose:    Event procedure for WM_NCPAINT message.
; Arguments:  Arg1: First message parameter (update region HANDLE).
;             Arg2: Second message parameter.
; Return:     eax = Zero if handled.
; Note:       The complete frame is repainted, the update region is ignored. The frame is small
;             and painted through a memory DC, so there is no visible penalty.

Method Window.OnNcPaint, uses xbx xsi, wParam:WPARAM, lParam:LPARAM
  local bSizeable:DWORD

  SetObject xsi
  invoke NCIsEnabled, [xsi].hWnd, [xsi].pNCTheme
  .if eax == FALSE
    OCall xsi.DefProc, WM_NCPAINT, wParam, lParam
  .else
    ;With NCF_KEEP_MENU the OS repaints the menu bar, clipped to the menu band, so that it
    ;cannot touch the frame the object paints itself.
    invoke NCKeepsMenu, [xsi].hWnd, [xsi].pNCTheme
    .if eax != FALSE
      invoke NCPaintMenuBar, [xsi].hWnd, [xsi].pNCTheme, addr [xsi].NCMargin.left
    .endif
    OCall xsi.UpdateNC
    ;The scroll bars are painted by the OS the same way, clipped to their own area. It places
    ;them from the client rectangle, which OnNcCalcSize has reduced by their size.
    invoke NCScrollBarRgn, [xsi].hWnd
    .if xax != NULL
      mov xbx, xax
      OCall xsi.DefProc, WM_NCPAINT, xbx, 0
      invoke DeleteObject, xbx                          ;Our region, so we delete it
    .endif
    invoke NCIsSizeable, [xsi].hWnd, [xsi].pNCTheme
    mov bSizeable, eax
    invoke NCPaintSizeBox, [xsi].hWnd, bSizeable
    xor eax, eax
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnNcActivate
; Purpose:    Event procedure for WM_NCACTIVATE message. The active state is stored and the frame
;             is repainted with the corresponding color set.
; Arguments:  Arg1: First message parameter (TRUE = active).
;             Arg2: Second message parameter.
; Return:     eax = TRUE to allow the activation change.

Method Window.OnNcActivate, uses xsi, wParam:WPARAM, lParam:LPARAM
  SetObject xsi
  invoke NCIsEnabled, [xsi].hWnd, [xsi].pNCTheme
  .if eax == FALSE
    OCall xsi.DefProc, WM_NCACTIVATE, wParam, lParam
  .else
    .if wParam != FALSE
      or [xsi].dNCState, NCS_ACTIVE
    .else
      and [xsi].dNCState, not NCS_ACTIVE
      m2z [xsi].dNCHotItem
    .endif
    ;With NCF_KEEP_MENU DefWindowProc has to see the message to keep its internal state in
    ;sync, but it must not repaint: lParam = -1 suppresses the repaint of the frame.
    invoke NCKeepsMenu, [xsi].hWnd, [xsi].pNCTheme
    .if eax != FALSE
      OCall xsi.DefProc, WM_NCACTIVATE, wParam, -1
      invoke NCPaintMenuBar, [xsi].hWnd, [xsi].pNCTheme, addr [xsi].NCMargin.left
    .endif
    OCall xsi.UpdateNC
    mov eax, TRUE                                       ;Don't let the OS draw the frame
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnNcHitTest
; Purpose:    Event procedure for WM_NCHITTEST message. Returns the sizing codes of the frame
;             borders, the caption button codes, the system menu code and the caption code.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter (screen coordinates).
; Return:     eax = Hit test code.

Method Window.OnNcHitTest, uses xbx xsi, wParam:WPARAM, lParam:LPARAM
  local NCM:NC_METRICS, WRect:RECT, dPosX:DWORD, dPosY:DWORD, dGrab:DWORD, dSizeable:DWORD
  local sdScreenX:SDWORD, sdScreenY:SDWORD

  SetObject xsi
  invoke NCIsEnabled, [xsi].hWnd, [xsi].pNCTheme
  .if eax == FALSE
    OCall xsi.DefProc, WM_NCHITTEST, wParam, lParam
  .else
    mov xbx, [xsi].pNCTheme
    invoke GetWindowRect, [xsi].hWnd, addr WRect
    ;Convert the screen coordinates into window relative coordinates
    mov xcx, lParam
    movsx eax, cx
    sub eax, WRect.left
    mov dPosX, eax
    mov xcx, lParam
    shr ecx, 16
    movsx eax, cx
    sub eax, WRect.top
    mov dPosY, eax
    ;Normalize the window rectangle
    mov eax, WRect.right
    sub eax, WRect.left
    mov WRect.right, eax
    mov eax, WRect.bottom
    sub eax, WRect.top
    mov WRect.bottom, eax
    m2z WRect.left
    m2z WRect.top
    invoke NCCalcMetrics, [xsi].hWnd, xbx, addr WRect, addr NCM, addr [xsi].NCMargin.left

    ;--- Sizing borders -------------------------------------------------------------------------
    m2z dSizeable
    .ifBitSet [xbx].NC_THEME.dFlags, NCF_SIZEABLE
      invoke IsZoomed, [xsi].hWnd
      .if eax == FALSE
        invoke GetWindowLongPtr, [xsi].hWnd, GWL_STYLE
        .ifBitSet eax, WS_THICKFRAME
          mov dSizeable, TRUE
        .endif
      .endif
    .endif
    .if dSizeable != FALSE
      ; The grab area lies completely inside the visible frame. A native window is grabbed on
      ; its invisible margin as well, but that margin is clipped away by the window region and
      ; clipped pixels receive no mouse input. NC_GRAB_WIDTH compensates for it, at the price
      ; of that many pixels of the client edge.
      mov eax, NCM.dBorder
      .if eax < NC_GRAB_WIDTH
        mov eax, NC_GRAB_WIDTH
      .endif
      mov dGrab, eax
      ;Columns
      mov eax, NCM.FrameRect.left
      add eax, dGrab
      mov ecx, dPosX
      .if sdword ptr ecx < eax
        mov edx, HTLEFT
      .else
        mov eax, NCM.FrameRect.right
        sub eax, dGrab
        .if sdword ptr ecx >= eax
          mov edx, HTRIGHT
        .else
          xor edx, edx
        .endif
      .endif
      ;Rows
      mov eax, NCM.FrameRect.top
      add eax, dGrab
      mov ecx, dPosY
      .if sdword ptr ecx < eax
        .if edx == HTLEFT
          mov eax, HTTOPLEFT
          ret
        .elseif edx == HTRIGHT
          mov eax, HTTOPRIGHT
          ret
        .else
          mov eax, HTTOP
          ret
        .endif
      .endif
      mov eax, NCM.FrameRect.bottom
      sub eax, dGrab
      .if sdword ptr ecx >= eax
        .if edx == HTLEFT
          mov eax, HTBOTTOMLEFT
          ret
        .elseif edx == HTRIGHT
          mov eax, HTBOTTOMRIGHT
          ret
        .else
          mov eax, HTBOTTOM
          ret
        .endif
      .endif
      .if edx != 0
        mov eax, edx
        ret
      .endif
    .endif

    ;--- Caption buttons ------------------------------------------------------------------------
    invoke NCPtInRect, addr NCM.CloseRect, dPosX, dPosY
    .if eax != FALSE
      mov eax, HTCLOSE
      ret
    .endif
    invoke NCPtInRect, addr NCM.MaxRect, dPosX, dPosY
    .if eax != FALSE
      mov eax, HTMAXBUTTON
      ret
    .endif
    invoke NCPtInRect, addr NCM.MinRect, dPosX, dPosY
    .if eax != FALSE
      mov eax, HTMINBUTTON
      ret
    .endif
    invoke NCPtInRect, addr NCM.HelpRect, dPosX, dPosY
    .if eax != FALSE
      mov eax, HTHELP
      ret
    .endif
    invoke NCPtInRect, addr NCM.IconRect, dPosX, dPosY
    .if eax != FALSE
      mov eax, HTSYSMENU
      ret
    .endif

    ;--- Caption band ---------------------------------------------------------------------------
    mov eax, NCM.FrameRect.top
    add eax, NCM.dCaption
    mov ecx, dPosY
    .if sdword ptr ecx < eax
      mov eax, NCM.FrameRect.top
      .if sdword ptr ecx >= eax
        mov eax, HTCAPTION
        ret
      .endif
    .endif

    ;--- Scroll bars ----------------------------------------------------------------------------
    ;Their codes make DefWindowProc track them on WM_NCLBUTTONDOWN.
    mov xcx, lParam
    movsx eax, cx                                       ;Screen coordinates
    mov sdScreenX, eax
    shr ecx, 16
    movsx eax, cx
    mov sdScreenY, eax
    invoke NCScrollHitTest, [xsi].hWnd, sdScreenX, sdScreenY, dSizeable
    .if eax != 0
      ret
    .endif

    ;Everything below the caption band belongs to the OS when the menu bar is kept, otherwise it
    ;is client area.
    invoke NCKeepsMenu, [xsi].hWnd, [xsi].pNCTheme
    .if eax != FALSE
      OCall xsi.DefProc, WM_NCHITTEST, wParam, lParam
    .else
      mov eax, HTCLIENT
    .endif
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnNcMouseMove
; Purpose:    Event procedure for WM_NCMOUSEMOVE message. Hot tracking of the caption buttons.
; Arguments:  Arg1: First message parameter (hit test code).
;             Arg2: Second message parameter.
; Return:     eax = Zero if handled.

Method Window.OnNcMouseMove, uses xsi, wParam:WPARAM, lParam:LPARAM
  local TME:TRACKMOUSEEVENT, dHot:DWORD

  SetObject xsi
  invoke NCIsEnabled, [xsi].hWnd, [xsi].pNCTheme
  .if eax == FALSE
    OCall xsi.DefProc, WM_NCMOUSEMOVE, wParam, lParam
  .else
    m2z dHot
    mov eax, DWORD ptr wParam
    .if eax == HTCLOSE || eax == HTMAXBUTTON || eax == HTMINBUTTON || eax == HTHELP
      mov dHot, eax
    .endif
    mov eax, dHot
    .if eax != [xsi].dNCHotItem
      mov [xsi].dNCHotItem, eax
      OCall xsi.UpdateNC
    .endif
    ;Arm the leave notification
    .ifBitClr [xsi].dNCState, NCS_TRACKING
      mov TME.cbSize, sizeof(TRACKMOUSEEVENT)
      mov TME.dwFlags, TME_LEAVE or TME_NONCLIENT
      m2m TME.hwndTrack, [xsi].hWnd, xax
      mov TME.dwHoverTime, 0
      invoke TrackMouseEvent, addr TME
      or [xsi].dNCState, NCS_TRACKING
    .endif
    xor eax, eax
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnNcMouseLeave
; Purpose:    Event procedure for WM_NCMOUSELEAVE message.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter.
; Return:     eax = Zero if handled.

Method Window.OnNcMouseLeave, uses xsi, wParam:WPARAM, lParam:LPARAM
  SetObject xsi
  and [xsi].dNCState, not NCS_TRACKING
  .ifBitClr [xsi].dNCState, NCS_CAPTURED
    .if [xsi].dNCHotItem != 0
      m2z [xsi].dNCHotItem
      OCall xsi.UpdateNC
    .endif
  .endif
  xor eax, eax
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnNcLButtonDown
; Purpose:    Event procedure for WM_NCLBUTTONDOWN message. The caption buttons are tracked by the
;             object, all other hit codes are handled by the OS (dragging, sizing, system menu).
; Arguments:  Arg1: First message parameter (hit test code).
;             Arg2: Second message parameter.
; Return:     eax = Zero if handled.

Method Window.OnNcLButtonDown, uses xsi, wParam:WPARAM, lParam:LPARAM
  SetObject xsi
  invoke NCIsEnabled, [xsi].hWnd, [xsi].pNCTheme
  .if eax == FALSE
    OCall xsi.DefProc, WM_NCLBUTTONDOWN, wParam, lParam
  .else
    mov eax, DWORD ptr wParam
    .if eax == HTCLOSE || eax == HTMAXBUTTON || eax == HTMINBUTTON || eax == HTHELP
      mov [xsi].dNCPushedItem, eax
      mov [xsi].dNCHotItem, eax
      or [xsi].dNCState, NCS_CAPTURED
      invoke SetCapture, [xsi].hWnd
      OCall xsi.UpdateNC
      xor eax, eax
    .else
      OCall xsi.DefProc, WM_NCLBUTTONDOWN, wParam, lParam
    .endif
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnNcLButtonUp
; Purpose:    Event procedure for WM_NCLBUTTONUP message. Normally the button release arrives as
;             WM_LBUTTONUP because of the mouse capture, this handler only protects against the
;             default caption button processing of the OS.
; Arguments:  Arg1: First message parameter (hit test code).
;             Arg2: Second message parameter.
; Return:     eax = Zero if handled.

Method Window.OnNcLButtonUp, uses xsi, wParam:WPARAM, lParam:LPARAM
  SetObject xsi
  invoke NCIsEnabled, [xsi].hWnd, [xsi].pNCTheme
  .if eax == FALSE
    OCall xsi.DefProc, WM_NCLBUTTONUP, wParam, lParam
  .else
    mov eax, DWORD ptr wParam
    .if eax == HTCLOSE || eax == HTMAXBUTTON || eax == HTMINBUTTON || eax == HTHELP
      invoke NCExecuteItem, [xsi].hWnd, eax
      xor eax, eax
    .else
      OCall xsi.DefProc, WM_NCLBUTTONUP, wParam, lParam
    .endif
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnMouseMove
; Purpose:    Event procedure for WM_MOUSEMOVE message. While a caption button holds the mouse
;             capture, the pressed state is updated according to the cursor position.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter.
; Return:     eax = Zero if handled.
; Note:       Descendants redefining this event must forward it with ACall.

Method Window.OnMouseMove, uses xbx xsi, wParam:WPARAM, lParam:LPARAM
  local Pt:POINT, dHit:DWORD

  SetObject xsi
  .ifBitSet [xsi].dNCState, NCS_CAPTURED
    ;Translate the client coordinates into a hit test code
    mov xcx, lParam
    movsx eax, cx
    mov Pt.x, eax
    mov xcx, lParam
    shr ecx, 16
    movsx eax, cx
    mov Pt.y, eax
    invoke ClientToScreen, [xsi].hWnd, addr Pt
    mov eax, Pt.y
    shl eax, 16
    mov ecx, Pt.x
    and ecx, 0FFFFh
    or eax, ecx
    mov dHit, eax
    invoke SendMessage, [xsi].hWnd, WM_NCHITTEST, 0, dHit
    mov ebx, [xsi].dNCPushedItem
    .if eax == ebx
      mov eax, ebx
    .else
      xor eax, eax
    .endif
    .if eax != [xsi].dNCHotItem
      mov [xsi].dNCHotItem, eax
      OCall xsi.UpdateNC
    .endif
    xor eax, eax
  .else
    OCall xsi.DefProc, WM_MOUSEMOVE, wParam, lParam
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnLButtonUp
; Purpose:    Event procedure for WM_LBUTTONUP message. Releases the caption button capture and
;             executes the corresponding system command.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter.
; Return:     eax = Zero if handled.
; Note:       Descendants redefining this event must forward it with ACall.

Method Window.OnLButtonUp, uses xbx xsi, wParam:WPARAM, lParam:LPARAM
  SetObject xsi
  .ifBitSet [xsi].dNCState, NCS_CAPTURED
    mov ebx, [xsi].dNCHotItem                           ;Zero if the cursor left the button
    and [xsi].dNCState, not NCS_CAPTURED
    m2z [xsi].dNCPushedItem
    m2z [xsi].dNCHotItem
    invoke ReleaseCapture
    OCall xsi.UpdateNC
    .if ebx != 0
      invoke NCExecuteItem, [xsi].hWnd, ebx
    .endif
    xor eax, eax
  .else
    OCall xsi.DefProc, WM_LBUTTONUP, wParam, lParam
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnSetText
; Purpose:    Event procedure for WM_SETTEXT message. The caption must be repainted.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter.
; Return:     eax = Result of the default processing.

Method Window.OnSetText, uses xbx xsi, wParam:WPARAM, lParam:LPARAM
  SetObject xsi
  OCall xsi.DefProc, WM_SETTEXT, wParam, lParam
  mov xbx, xax
  OCall xsi.UpdateNC
  mov xax, xbx
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnSetIcon
; Purpose:    Event procedure for WM_SETICON message. The caption must be repainted.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter.
; Return:     eax = Result of the default processing (previous icon HANDLE).

Method Window.OnSetIcon, uses xbx xsi, wParam:WPARAM, lParam:LPARAM
  SetObject xsi
  OCall xsi.DefProc, WM_SETICON, wParam, lParam
  mov xbx, xax
  OCall xsi.UpdateNC
  mov xax, xbx
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnWindowPosChanged
; Purpose:    Event procedure for WM_WINDOWPOSCHANGED message. While a theme with
;             NCF_SQUARE_CORNERS is installed, an explicit rectangular window region is applied
;             to the window.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter (-> WINDOWPOS).
; Return:     eax = Result of the default processing.
; Note:       The rounded corners of a window are not always drawn by the DWM. The theme engine
;             applies a window region with rounded top corners to the frame, and it does so again
;             after every WM_NCCALCSIZE. Clearing that region once has therefore no lasting
;             effect, an own region has to be set after every frame change. A rectangular region
;             covering the whole window rectangle suppresses the rounding of the theme engine and
;             of the DWM (Windows 11).
;             Price of an explicit window region: the window loses the drop shadow of the DWM.
;             DefWindowProc must be called first, it generates WM_SIZE and WM_MOVE out of this
;             message.

Method Window.OnWindowPosChanged, uses xbx xsi, wParam:WPARAM, lParam:LPARAM
  local WRect:RECT, dWidth:DWORD, dHeight:DWORD
  local dClipL:DWORD, dClipT:DWORD, dClipR:DWORD, dClipB:DWORD, dNeedRgn:DWORD

  SetObject xsi
  OCall xsi.DefProc, WM_WINDOWPOSCHANGED, wParam, lParam
  mov xbx, xax                                          ;Keep the result

  .ifBitClr [xsi].dNCState, NCS_RGN_BUSY
    m2z dNeedRgn
    invoke NCIsEnabled, [xsi].hWnd, [xsi].pNCTheme
    .if eax != FALSE
      ; The region serves two purposes. NCF_SQUARE_CORNERS: a rectangle over the whole window
      ; rectangle suppresses the rounded corners the theme engine applies after every frame
      ; change. NCF_KEEP_SIZE: the invisible margins are clipped away, so the window keeps the
      ; visible size it had although its rectangle was not touched. Both end up in the same
      ; rectangular region, the margins being zero in the first case and for a maximized window.
      ; A window with a region has no drop shadow and no rounded corners, and the clipped
      ; margins receive no mouse input (see NC_GRAB_WIDTH).
      ;  NCF_SQUARE_CORNERS: a rectangle over the whole window rectangle suppresses the rounded
      ;                      corners the theme engine applies after every frame change.
      ;  NCF_KEEP_SIZE:      the invisible margins of the window rectangle are clipped away, so
      ;                      the window keeps the visible size it had before the theme was
      ;                      installed although its rectangle was not touched. Without this the
      ;                      frame painting would make the window look bigger.
      ;  Both end up in the same rectangular region, the margins are zero for the first case and
      ;  for a maximized window. A window with a region has no drop shadow and no rounded
      ;  corners, and the clipped margins no longer receive mouse input: the grab area for
      ;  resizing lies inside the visible frame (see NCGRAB in OnNcHitTest).
      mov xax, [xsi].pNCTheme
      .ifBitSet [xax].NC_THEME.dFlags, NCF_SQUARE_CORNERS
        mov dNeedRgn, TRUE
      .endif
      mov xax, [xsi].pNCTheme
      .ifBitSet [xax].NC_THEME.dFlags, NCF_KEEP_SIZE
        mov dNeedRgn, TRUE
      .endif
      ;A child window has neither rounded corners nor invisible margins, a region would only
      ;clip it. An MDI child keeps the size it has when it is maximized, see below.
      invoke GetWindowLongPtr, [xsi].hWnd, GWL_STYLE
      and eax, WS_CHILD
      .if eax != 0
        m2z dNeedRgn
      .endif
      .if dNeedRgn != FALSE
        invoke IsIconic, [xsi].hWnd
        .if eax == FALSE
          invoke GetWindowRect, [xsi].hWnd, addr WRect
          mov eax, WRect.right
          sub eax, WRect.left
          mov dWidth, eax
          mov eax, WRect.bottom
          sub eax, WRect.top
          mov dHeight, eax
          ;--- Clip rectangle, the margins only for a restored window ---------- ;
          m2z dClipL
          m2z dClipT
          m2m dClipR, dWidth, eax
          m2m dClipB, dHeight, eax
          invoke IsZoomed, [xsi].hWnd
          .if eax == FALSE
            m2m dClipL, [xsi].NCMargin.left, eax
            m2m dClipT, [xsi].NCMargin.top, eax
            mov eax, dWidth
            sub eax, [xsi].NCMargin.right
            mov dClipR, eax
            mov eax, dHeight
            sub eax, [xsi].NCMargin.bottom
            mov dClipB, eax
          .endif
          ;Only when the size really changed. Setting the region on every position change
          ;costs a lot and, with bRedraw = FALSE, suppresses the redraw the OS had planned.
          mov eax, dWidth
          mov ecx, dHeight
          .if eax != [xsi].dNCRgnWidth || ecx != [xsi].dNCRgnHeight
            mov eax, dClipR
            sub eax, dClipL
            mov ecx, dClipB
            sub ecx, dClipT
            .if sdword ptr eax > 0 && sdword ptr ecx > 0
              invoke CreateRectRgn, dClipL, dClipT, dClipR, dClipB
              .if xax != NULL
                or [xsi].dNCState, NCS_RGN_BUSY
                ;On success the OS owns the region, it must not be deleted here.
                invoke SetWindowRgn, [xsi].hWnd, xax, TRUE
                and [xsi].dNCState, not NCS_RGN_BUSY
                m2m [xsi].dNCRgnWidth, dWidth, eax
                m2m [xsi].dNCRgnHeight, dHeight, eax
              .endif
            .endif
          .endif
        .endif
      .endif
    .endif

    ;A region that is no longer wanted is given back. This happens when the custom frame is
    ;suspended (a maximized MDI child, see NCIsEnabled): the region still has the size of the
    ;restored window and would clip the maximized one to it.
    .if dNeedRgn == FALSE && [xsi].dNCRgnWidth != 0
      or [xsi].dNCState, NCS_RGN_BUSY
      invoke SetWindowRgn, [xsi].hWnd, NULL, TRUE
      and [xsi].dNCState, not NCS_RGN_BUSY
      m2z [xsi].dNCRgnWidth
      m2z [xsi].dNCRgnHeight
    .endif
  .endif

  mov xax, xbx
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.OnUAHDrawCaption / Window.OnUAHDrawFrame
; Purpose:    Swallow the undocumented messages that the OS sends to draw the themed caption and
;             frame over a custom painted non client area.
; Arguments:  Arg1: First message parameter.
;             Arg2: Second message parameter.
; Return:     eax = Zero if handled.

Method Window.OnUAHDrawCaption, uses xsi, wParam:WPARAM, lParam:LPARAM
  SetObject xsi
  invoke NCIsEnabled, [xsi].hWnd, [xsi].pNCTheme
  .if eax == FALSE
    OCall xsi.DefProc, WM_NCUAHDRAWCAPTION, wParam, lParam
  .else
if NC_SWALLOW_UAH
    xor eax, eax
else
    OCall xsi.DefProc, WM_NCUAHDRAWCAPTION, wParam, lParam
    OCall xsi.UpdateNC                                  ;Repaint over the system caption
endif
  .endif
MethodEnd

Method Window.OnUAHDrawFrame, uses xsi, wParam:WPARAM, lParam:LPARAM
  SetObject xsi
  invoke NCIsEnabled, [xsi].hWnd, [xsi].pNCTheme
  .if eax == FALSE
    OCall xsi.DefProc, WM_NCUAHDRAWFRAME, wParam, lParam
  .else
if NC_SWALLOW_UAH
    xor eax, eax
else
    OCall xsi.DefProc, WM_NCUAHDRAWFRAME, wParam, lParam
    OCall xsi.UpdateNC                                  ;Repaint over the system frame
endif
  .endif
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.Done
; Purpose:    Release the non client resources and finalize the object.
; Arguments:  None.
; Return:     Nothing.

Method Window.Done, uses xsi
  SetObject xsi
  .if [xsi].hWnd != 0
    invoke KillTimer, [xsi].hWnd, IDT__NCFLASH_
  .endif
  .if [xsi].hNCFont != 0
    invoke DeleteObject, [xsi].hNCFont
    mov [xsi].hNCFont, 0
  .endif
  .if [xsi].hNCGlyphFont != 0
    invoke DeleteObject, [xsi].hNCGlyphFont
    mov [xsi].hNCGlyphFont, 0
  .endif
  ACall xsi.Done
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.DefProc
; Purpose:    Default processing of a window message. Every non client event procedure of this
;             object routes the messages it does not consume through this method instead of
;             calling DefWindowProc itself.
; Arguments:  Arg1: Message identifier.
;             Arg2: First message parameter.
;             Arg3: Second message parameter.
; Return:     eax = Result of the default processing, it depends on the message ID.
; Note:       Not every window class answers to DefWindowProc. An MDI child window has to use
;             DefMDIChildProc and an MDI frame window DefFrameProc, otherwise the activation and
;             the system commands of the MDI machinery are lost. Both only need to redefine this
;             single method, the non client code above stays untouched.

Method Window.DefProc, uses xsi, uMsg:DWORD, wParam:WPARAM, lParam:LPARAM
  SetObject xsi
  invoke DefWindowProc, [xsi].hWnd, uMsg, wParam, lParam
MethodEnd

; --------------------------------------------------------------------------------------------------
; Method:     Window.WindowProc
; Purpose:    Dispatching of window messages.
; Arguments:  Arg1: Message identifier.
;             Arg2: First message parameter.
;             Arg3: Second message parameter.
; Return:     eax = This value is the result of the message processing and depends on the msg ID.
;             Window HANDLE is passed in pSelf (hidden parameter).

Method Window.WndProc, uses xsi, uMsg:DWORD, wParam:WPARAM, lParam:LPARAM
;  DbgMessage uMsg, "Window.WndProc"
  .if uMsg == WM_NCCREATE
    mov xax, lParam
    mov xsi, [xax].CREATESTRUCT.lpCreateParams
    test xsi, xsi
    jz @@DefProc                                        ;Goto handler defined in DispatchEvent
    mrm [xsi].$Obj(Window).hWnd, pSelf, xcx             ;pSelf = hWnd
    invoke SetWindowLongPtr, xcx, GWLP_USERDATA, xsi
  .else
    invoke GetWindowLongPtr, pSelf, GWLP_USERDATA       ;If GWLP_USERDATA wasn't set,
    test xax, xax                                       ;  it returns NULL
    jz @@DefProc                                        ;Goto handler defined in DispatchEvent
    mov xsi, xax
  .endif
  DispatchEvent <DefWindowProc, pSelf>                  ;xsi -> Object Instance
MethodEnd

endif
