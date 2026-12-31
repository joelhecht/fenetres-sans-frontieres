@echo off
rem Installe le pilote SudoVDA : DLL de l'auteur, couverte par notre catalogue signé localement (sudovda.cat).
rem À lancer dans une invite de commandes en administrateur.
rem Le certificat n'est approuvé que le temps de l'installation : il est retiré aussitôt après.
setlocal
set EMPREINTE=1FD96A8157DAA13F6E63C9B9FA3C3D375A1E0A42
set CLASSE="4D36E968-E325-11CE-BFC1-08002BE10318"
pushd "%~dp0"

echo === Certificat approuve pour la duree de l'installation
certutil -addstore -f root signature_locale.cer
certutil -addstore -f TrustedPublisher signature_locale.cer

echo === Retrait d'un ancien pilote (une erreur est normale s'il n'y en a pas)
"%~dp0nefconc.exe" --remove-device-node --hardware-id root\sudomaker\sudovda --class-guid %CLASSE%

echo === Installation du pilote
"%~dp0nefconc.exe" --create-device-node --class-name Display --class-guid %CLASSE% --hardware-id root\sudomaker\sudovda
"%~dp0nefconc.exe" --install-driver --inf-path "SudoVDA.inf"
set CODE=%ERRORLEVEL%

echo === Retrait du certificat
certutil -delstore root %EMPREINTE%
certutil -delstore TrustedPublisher %EMPREINTE%

popd
echo === Code de l'installation : %CODE%
exit /b %CODE%
