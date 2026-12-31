@echo off
rem Retire le périphérique SudoVDA. À lancer dans une invite de commandes en administrateur.
rem Le paquet reste dans le magasin de pilotes de Windows : pnputil /delete-driver le supprime.
pushd "%~dp0"
"%~dp0nefconc.exe" --remove-device-node --hardware-id root\sudomaker\sudovda --class-guid "4D36E968-E325-11CE-BFC1-08002BE10318"
set CODE=%ERRORLEVEL%
popd
exit /b %CODE%
