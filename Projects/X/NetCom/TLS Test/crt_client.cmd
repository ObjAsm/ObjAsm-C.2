:: Client Key
openssl genrsa -out client.key 2048

:: CSR
openssl req -new -key client.key -out client.csr -subj "/CN=ObjAsm Test Client/O=ObjAsm/C=DE"
:: Sign the client certificate with the CA
openssl x509 -req -in client.csr -CA ca.crt -CAkey ca.key -CAcreateserial -out client.crt -days 365 -extfile client_ext.cnf

:: Create and import the PFX
openssl pkcs12 -export -out client.pfx -inkey client.key -in client.crt -certfile ca.crt -name "ObjAsm Test Client"

certutil -user -importpfx MY client.pfx
