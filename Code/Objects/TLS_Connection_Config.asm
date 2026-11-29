; ==================================================================================================
; Title:      TLS_Connection_Config.asm
; Author:     Kai Liebenau
; Version:    C.2.1
; Purpose:    ObjAsm compilation file for TLS_Connection_Config object.
; Notes:      Version C.2.1
;             - Initial release (before compiled into NetCom).
; ==================================================================================================


% include Objects.cop

;Add here all files that build the inheritance path and referenced objects
LoadObjects Primer
LoadObjects TLS_Context                                 ;SP_PROT_xxx fallback definitions

;Add here the file that defines the object(s) to be included in the library
MakeObjects TLS_Connection_Config

end
