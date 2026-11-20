; ==================================================================================================
; Title:      StrReplaceWithCopyW.asm
; Author:     G. Friedrich
; Version:    C.1.0
; Notes:      Version C.1.0, October 2026
;               - Initial release.
; ==================================================================================================


% include @Environ(OBJASM_PATH)\\Code\\OA_Setup64.inc
TARGET_STR_TYPE = STR_TYPE_WIDE
% include &ObjMemPath&ObjMemWin.cop

ProcName textequ <StrReplaceWithCopyW>

; --------------------------------------------------------------------------------------------------
; Procedure:  StrReplaceWithCopyW
; Purpose:    Dispose a WIDE string and replace it with a a copy of another WIDE string.
; Arguments:  Arg1: -> -> WIDE String to be replaced.
;             Arg2: -> Replacing source WIDE string.
; Return:     rax -> Replacing WIDE string copy or NULL if failed.

% include &ObjMemPath&Common\StrReplaceWithCopy_TX.inc

end
