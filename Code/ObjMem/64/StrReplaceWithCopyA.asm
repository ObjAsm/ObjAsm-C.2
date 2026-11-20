; ==================================================================================================
; Title:      StrReplaceWithCopyA.asm
; Author:     G. Friedrich
; Version:    C.1.0
; Notes:      Version C.1.0, October 2026
;               - Initial release.
; ==================================================================================================


% include @Environ(OBJASM_PATH)\\Code\\OA_Setup64.inc
TARGET_STR_TYPE = STR_TYPE_ANSI
% include &ObjMemPath&ObjMemWin.cop

ProcName textequ <StrReplaceWithCopyA>

; --------------------------------------------------------------------------------------------------
; Procedure:  StrReplaceWithCopyA
; Purpose:    Dispose an ANSI string and replace it with a a copy of another ANSI string.
; Arguments:  Arg1: -> -> ANSI String to be replaced.
;             Arg2: -> Replacing source ANSI string.
; Return:     rax -> Replacing ANSI string copy or NULL if failed.

% include &ObjMemPath&Common\StrReplaceWithCopy_TX.inc

end
