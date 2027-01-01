cmake_minimum_required(VERSION 3.20)
# Numéro de version du produit, montré partout d'après cette ligne (programme/version_produit.h.in)
project(partage_fenetres VERSION 0.12.1 LANGUAGES C RC)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
# Bibliothèque d'exécution intégrée aux exécutables : ils se copient tels quels sur un poste sans Visual Studio
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
# Générateur conseillé : "Visual Studio 18 2026". NMake ne sait pas lire les chemins contenant des accents.
# Les options d'analyse pour les éditeurs sont dans compile_flags.txt, à la racine.

if(MSVC)
    # C4201 : structures anonymes, omniprésentes dans les en-têtes du kit Windows
    add_compile_options(/W4 /wd4201 /utf-8)
endif()

# Cœur portable, sans dépendance au système. LZ4 et Monocypher sont des bibliothèques tierces, compilées telles quelles.
add_library(commun STATIC
    source/commun/aiguillage_clavier.c
    source/commun/bascule_video.c
    source/commun/annonce.c
    source/commun/chiffrement.c
    source/commun/cles_du_projet.c
    source/commun/conversion_nv12.c
    source/commun/codes_touches.c
    source/commun/glisser.c
    source/commun/image_fond.c
    source/commun/liste_bouton.c
    source/commun/morceaux.c
    source/commun/paquet_signe.c
    source/commun/pourtour.c
    source/commun/postes_appaires.c
    source/commun/presse_papiers.c
    source/commun/reglages.c
    source/commun/resultat_mise_a_jour.c
    source/commun/description_ecrans.c
    source/commun/echange_mise_a_jour.c
    source/commun/etat_fenetres.c
    source/commun/fiche_poste.c
    source/commun/geometrie.c
    source/commun/protocole.c
    source/commun/tuiles.c
    source/commun/video.c
    externe/lz4/lz4.c
    externe/monocypher/monocypher.c)
target_include_directories(commun PUBLIC source/commun
    PRIVATE externe/lz4 externe/monocypher ${CMAKE_CURRENT_BINARY_DIR}/genere)

# Couche propre à Windows
add_library(plateforme_windows STATIC
    source/windows/accord_mise_a_jour.c
    source/windows/capture_ecran.c
    source/windows/capture_fenetre.c
    source/windows/changement_source.c
    source/windows/clavier_visuel.c
    source/windows/cles_postes.c
    source/windows/corbeille.c
    source/windows/curseur_affiche.c
    source/windows/curseur_interdit.c
    source/windows/decouverte.c
    source/windows/diffusion.c
    source/windows/identite_fenetres.c
    source/windows/identite_miroirs.c
    source/windows/ecrans_locaux.c
    source/windows/disposition_retenue.c
    source/windows/frappe_windows.c
    source/windows/ecrans_virtuels.c
    source/windows/zone_de_travail.c
    source/windows/entrees.c
    source/windows/dossiers_refuses.c
    source/windows/ecriture_source.c
    source/windows/fichier_intact.c
    source/windows/fichiers_demande.c
    source/windows/fichiers_source.c
    source/windows/suivi_originaux.c
    source/windows/tenue_originaux.c
    source/windows/forme_curseur.c
    source/windows/forme_fenetre.c
    source/windows/html_presse_papiers.c
    source/windows/image_presse_papiers.c
    source/windows/inventaire_fenetres.c
    source/windows/lancement_explorateur.c
    source/windows/liste_bouton_windows.c
    source/windows/miroirs.c
    source/windows/mise_a_jour.c
    source/windows/mise_a_jour_en_session.c
    source/windows/site_officiel.c
    source/windows/mise_a_echelle.c
    source/windows/noms_reseau.c
    source/windows/objet_donnees_presse_papiers.c
    source/windows/ouverture_element.c
    source/windows/pastilles_boutons.c
    source/windows/suivi_listes.c
    source/windows/pilote_ecran.c
    source/windows/presse_papiers_windows.c
    source/windows/rejoueur.c
    source/windows/video_windows.c
    source/windows/reseau.c
    source/windows/zones_miroirs.c)
target_include_directories(plateforme_windows PUBLIC source/windows PRIVATE externe)
target_compile_definitions(plateforme_windows PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
target_link_libraries(plateforme_windows
    PUBLIC commun user32 gdi32 shcore shell32 shlwapi ole32 propsys dwmapi d3d11 dxgi dxguid ws2_32 winhttp iphlpapi runtimeobject
           bcrypt crypt32 windowscodecs advapi32
    PRIVATE cldapi setupapi cfgmgr32 mfplat mfuuid wmcodecdspuuid strmiids oleaut32)

# Un poste du partage : liaison, écrans virtuels, fenêtres montrées et affichées, gestes échangés
add_library(poste STATIC
    source/windows/afficher_fenetres.c
    source/windows/capture_outil.c
    source/windows/cibles_depot.c
    source/windows/diagnostic.c
    source/windows/enveloppe_objet.c
    source/windows/etat_liaison.c
    source/windows/glisser_windows.c
    source/windows/image_glisser_montree.c
    source/windows/inscription_listes.c
    source/windows/mode_capture.c
    source/windows/montrer_fenetres.c
    source/windows/poste.c
    source/windows/rejeu_distant.c
    source/windows/saisie_invisible.c
    source/windows/video_rapportee.c)
# Les textes et leurs fichiers de langue vont dans chaque exécutable : une bibliothèque statique perdrait la ressource
target_include_directories(poste PRIVATE programme)
target_link_libraries(poste PUBLIC plateforme_windows INTERFACE textes PRIVATE winmm dbghelp wtsapi32 uuid oleaut32)

configure_file(programme/version_produit.h.in genere/version_produit.h @ONLY)

# Textes montrés à l'utilisateur : chaque fichier d'i18n/ devient une ressource, LANGUE_FR pour fr.txt.
# Une langue ajoutée est prise à la compilation suivante, sans rien changer ici.
file(GLOB FICHIERS_LANGUES CONFIGURE_DEPENDS i18n/*.txt)
set(RESSOURCES_LANGUES "")
foreach(fichier ${FICHIERS_LANGUES})
    get_filename_component(code ${fichier} NAME_WE)
    string(TOUPPER ${code} code_majuscule)
    string(APPEND RESSOURCES_LANGUES "LANGUE_${code_majuscule} RCDATA \"${code}.txt\"\n")
endforeach()
file(CONFIGURE OUTPUT genere/langues.rc CONTENT "${RESSOURCES_LANGUES}" @ONLY)
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/genere/langues.rc PROPERTIES OBJECT_DEPENDS "${FICHIERS_LANGUES}")
add_library(textes INTERFACE)
target_sources(textes INTERFACE ${CMAKE_SOURCE_DIR}/programme/textes.c ${CMAKE_CURRENT_BINARY_DIR}/genere/langues.rc)
target_include_directories(textes INTERFACE ${CMAKE_SOURCE_DIR}/programme ${CMAKE_SOURCE_DIR}/source/windows
                           ${CMAKE_SOURCE_DIR}/i18n)

# Le programme du partage, le même sur les deux postes
add_executable(partage programme/partage.c programme/journal.c programme/service.c programme/programmes_installes.c
               programme/partage.rc)
target_include_directories(partage PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/genere)
target_link_libraries(partage PRIVATE poste oleaut32 wtsapi32 userenv sas)

# L'icône du partage dans la zone de notification : sans console, lancée à l'ouverture de chaque session
# Les fichiers des postes (cles_postes.c) y sont compilés aussi, pour la liste des postes appairés
# La recherche des postes présents (presents.c) y diffuse sa question comme le partage ses annonces (diffusion.c)
# Les avis sur les fichiers modifiés ici reconnaissent ceux que le partage a posés (cldapi)
add_executable(icone_partage WIN32 programme/icone_partage.c programme/icone_dessinee.c programme/liste_postes.c
               programme/presents.c
               programme/question_mise_a_jour.c programme/texte_liaison.c programme/avis_fichiers.c
               programme/logiciels_semblables.c programme/notification_moderne.c programme/diagnostic_poste.c
               programme/releve_diagnostic.c programme/lecture_tube.c programme/panneau.c programme/dessin_panneau.c
               programme/saisie_poste.c programme/question_appairage.c programme/menu_dessine.c
               programme/fenetre_connexion.c programme/question_panneau.c
               programme/attente_mise_a_jour.c programme/fin_attente.c
               programme/disposition_montree.c programme/logiciels_tiers.c programme/postes_montres.c
               programme/versions_montrees.c programme/controle_langue.c programme/essai_traduction.c
               source/windows/fichier_intact.c source/windows/pilote_ecran.c
               source/windows/cles_postes.c source/windows/diffusion.c programme/programmes_installes.c
               programme/icone_partage.rc)
target_include_directories(icone_partage PRIVATE programme source/windows ${CMAKE_CURRENT_BINARY_DIR}/genere)
target_compile_definitions(icone_partage PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
target_link_libraries(icone_partage PRIVATE textes plateforme_windows commun user32 gdi32 shell32 advapi32 ole32 comctl32
                      bcrypt crypt32 ws2_32 iphlpapi setupapi cfgmgr32 cldapi wtsapi32 runtimeobject windowscodecs dwmapi uxtheme)

# Paquet de mise à jour, qui porte les deux programmes et les installe : à signer par signer_paquet
add_executable(paquet_echange programme/paquet_echange.c programme/mise_en_place.c programme/journal.c
               programme/programmes_installes.c programme/paquet_echange.rc)
add_dependencies(paquet_echange partage icone_partage)
target_include_directories(paquet_echange PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/genere $<TARGET_FILE_DIR:partage>)
target_link_libraries(paquet_echange PRIVATE plateforme_windows version wtsapi32 userenv)

# Signature des paquets de mise à jour : seul programme à manier une clé privée
add_executable(signer_paquet outils/signer_paquet.c outils/cle_privee.c)
target_include_directories(signer_paquet PRIVATE externe/monocypher)
target_link_libraries(signer_paquet PRIVATE plateforme_windows)

# Dessin de l'icône, pour fabriquer_icone.ps1
add_executable(dessiner_icone outils/dessiner_icone.c programme/icone_dessinee.c)
target_include_directories(dessiner_icone PRIVATE programme)
target_link_libraries(dessiner_icone PRIVATE gdi32 user32)

# Tests du cœur portable
enable_testing()
add_executable(test_annonce tests/test_annonce.c)
target_link_libraries(test_annonce PRIVATE commun)
add_test(NAME annonce COMMAND test_annonce)

add_executable(test_description_ecrans tests/test_description_ecrans.c)
target_link_libraries(test_description_ecrans PRIVATE commun)
add_test(NAME description_ecrans COMMAND test_description_ecrans)

add_executable(test_geometrie tests/test_geometrie.c)
target_link_libraries(test_geometrie PRIVATE commun)
add_test(NAME geometrie COMMAND test_geometrie)

add_executable(test_suivi_curseur tests/test_suivi_curseur.c)
target_link_libraries(test_suivi_curseur PRIVATE commun)
add_test(NAME suivi_curseur COMMAND test_suivi_curseur)

add_executable(test_pourtour tests/test_pourtour.c)
target_link_libraries(test_pourtour PRIVATE commun)
add_test(NAME pourtour COMMAND test_pourtour)

add_executable(test_liste_bouton tests/test_liste_bouton.c)
target_link_libraries(test_liste_bouton PRIVATE commun)
add_test(NAME liste_bouton COMMAND test_liste_bouton)

add_executable(test_aiguillage_clavier tests/test_aiguillage_clavier.c)
target_link_libraries(test_aiguillage_clavier PRIVATE commun)
add_test(NAME aiguillage_clavier COMMAND test_aiguillage_clavier)

add_executable(test_codes_touches tests/test_codes_touches.c)
target_link_libraries(test_codes_touches PRIVATE commun)
add_test(NAME codes_touches COMMAND test_codes_touches)

add_executable(test_identite_fenetre tests/test_identite_fenetre.c)
target_link_libraries(test_identite_fenetre PRIVATE plateforme_windows)
add_test(NAME identite_fenetre COMMAND test_identite_fenetre)

add_executable(test_forme_fenetre tests/test_forme_fenetre.c)
target_link_libraries(test_forme_fenetre PRIVATE plateforme_windows)
add_test(NAME forme_fenetre COMMAND test_forme_fenetre)

add_executable(test_protocole tests/test_protocole.c)
target_link_libraries(test_protocole PRIVATE commun)
add_test(NAME protocole COMMAND test_protocole)

add_executable(test_formes_figees tests/test_formes_figees.c)
target_link_libraries(test_formes_figees PRIVATE commun)
add_test(NAME formes_figees COMMAND test_formes_figees)

add_executable(test_paquet_signe tests/test_paquet_signe.c outils/cle_privee.c)
target_include_directories(test_paquet_signe PRIVATE outils externe/monocypher)
target_link_libraries(test_paquet_signe PRIVATE commun)
add_test(NAME paquet_signe COMMAND test_paquet_signe)

add_executable(test_echange_mise_a_jour tests/test_echange_mise_a_jour.c outils/cle_privee.c)
target_include_directories(test_echange_mise_a_jour PRIVATE outils externe/monocypher)
target_link_libraries(test_echange_mise_a_jour PRIVATE commun)
add_test(NAME echange_mise_a_jour COMMAND test_echange_mise_a_jour)

add_executable(test_presse_papiers tests/test_presse_papiers.c)
target_link_libraries(test_presse_papiers PRIVATE commun)
add_test(NAME presse_papiers COMMAND test_presse_papiers)

add_executable(test_conversion_nv12 tests/test_conversion_nv12.c)
target_link_libraries(test_conversion_nv12 PRIVATE commun)
add_test(NAME conversion_nv12 COMMAND test_conversion_nv12)
add_executable(test_bascule_video tests/test_bascule_video.c)
target_link_libraries(test_bascule_video PRIVATE commun)
add_test(NAME bascule_video COMMAND test_bascule_video)

add_executable(test_morceaux tests/test_morceaux.c)
target_link_libraries(test_morceaux PRIVATE commun)
add_test(NAME morceaux COMMAND test_morceaux)

add_executable(test_glisser tests/test_glisser.c)
target_link_libraries(test_glisser PRIVATE commun)
add_test(NAME glisser COMMAND test_glisser)

add_executable(test_image_fond tests/test_image_fond.c)
target_link_libraries(test_image_fond PRIVATE commun)
add_test(NAME image_fond COMMAND test_image_fond)

add_executable(test_html_presse_papiers tests/test_html_presse_papiers.c)
target_link_libraries(test_html_presse_papiers PRIVATE plateforme_windows)
add_test(NAME html_presse_papiers COMMAND test_html_presse_papiers)

add_executable(test_copie_confidentielle tests/test_copie_confidentielle.c)
target_link_libraries(test_copie_confidentielle PRIVATE plateforme_windows)
add_test(NAME copie_confidentielle COMMAND test_copie_confidentielle)

# Le test compile lui-même rejeu_distant.c et entrees.c : le premier avec un rejeu simulé, le second pour ses fonctions internes
add_executable(test_journal_sans_frappes tests/test_journal_sans_frappes.c tests/reprise_au_clavier.c)
target_link_libraries(test_journal_sans_frappes PRIVATE poste)
add_test(NAME journal_sans_frappes COMMAND test_journal_sans_frappes)

add_executable(test_chiffrement tests/test_chiffrement.c)
target_link_libraries(test_chiffrement PRIVATE commun)
add_test(NAME chiffrement COMMAND test_chiffrement)

add_executable(test_postes_appaires tests/test_postes_appaires.c)
target_link_libraries(test_postes_appaires PRIVATE commun)
add_test(NAME postes_appaires COMMAND test_postes_appaires)

add_executable(test_reglages tests/test_reglages.c)
target_link_libraries(test_reglages PRIVATE commun)
add_test(NAME reglages COMMAND test_reglages)

add_executable(test_vignette tests/test_vignette.c)
target_link_libraries(test_vignette PRIVATE plateforme_windows)
add_test(NAME vignette COMMAND test_vignette)

add_executable(test_cles_postes tests/test_cles_postes.c)
target_link_libraries(test_cles_postes PRIVATE plateforme_windows)
add_test(NAME cles_postes COMMAND test_cles_postes)

add_executable(test_fichiers_demande tests/test_fichiers_demande.c)
target_link_libraries(test_fichiers_demande PRIVATE plateforme_windows)
add_test(NAME fichiers_demande COMMAND test_fichiers_demande)

add_executable(test_renvoi_fichiers tests/test_renvoi_fichiers.c programme/avis_fichiers.c)
target_include_directories(test_renvoi_fichiers PRIVATE programme)
target_link_libraries(test_renvoi_fichiers PRIVATE textes plateforme_windows)
add_test(NAME renvoi_fichiers COMMAND test_renvoi_fichiers)

add_executable(test_creation_fichiers tests/test_creation_fichiers.c)
target_link_libraries(test_creation_fichiers PRIVATE plateforme_windows)
add_test(NAME creation_fichiers COMMAND test_creation_fichiers)

add_executable(test_changement_fichiers tests/test_changement_fichiers.c)
target_link_libraries(test_changement_fichiers PRIVATE plateforme_windows)
add_test(NAME changement_fichiers COMMAND test_changement_fichiers)
# renvoi_fichiers compte les fichiers laissés dans tout %USERPROFILE%\partage
set_tests_properties(fichiers_demande renvoi_fichiers creation_fichiers changement_fichiers PROPERTIES RESOURCE_LOCK dossier_partage)

add_executable(test_dossiers_refuses tests/test_dossiers_refuses.c)
target_link_libraries(test_dossiers_refuses PRIVATE plateforme_windows)
add_test(NAME dossiers_refuses COMMAND test_dossiers_refuses)
# Il mesure des durées : jamais en même temps que d'autres
set_tests_properties(dossiers_refuses PROPERTIES RUN_SERIAL TRUE)

add_executable(test_tenue_originaux tests/test_tenue_originaux.c)
target_link_libraries(test_tenue_originaux PRIVATE plateforme_windows)
add_test(NAME tenue_originaux COMMAND test_tenue_originaux)

# Le test compile lui-même noms_reseau.c, avec une recherche de noms simulée
add_executable(test_noms_reseau tests/test_noms_reseau.c)
target_compile_definitions(test_noms_reseau PRIVATE _WINSOCK_DEPRECATED_NO_WARNINGS)
target_link_libraries(test_noms_reseau PRIVATE plateforme_windows)
add_test(NAME noms_reseau COMMAND test_noms_reseau)

add_executable(test_resultat_mise_a_jour tests/test_resultat_mise_a_jour.c)
target_compile_definitions(test_resultat_mise_a_jour PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(test_resultat_mise_a_jour PRIVATE commun)
add_test(NAME resultat_mise_a_jour COMMAND test_resultat_mise_a_jour)

add_executable(test_accord_mise_a_jour tests/test_accord_mise_a_jour.c)
target_link_libraries(test_accord_mise_a_jour PRIVATE plateforme_windows)
add_test(NAME accord_mise_a_jour COMMAND test_accord_mise_a_jour)

add_executable(test_site_officiel tests/test_site_officiel.c outils/cle_privee.c)
target_include_directories(test_site_officiel PRIVATE outils externe/monocypher)
target_link_libraries(test_site_officiel PRIVATE plateforme_windows)
add_test(NAME site_officiel COMMAND test_site_officiel)

add_executable(test_mise_a_jour_en_session tests/test_mise_a_jour_en_session.c outils/cle_privee.c)
target_include_directories(test_mise_a_jour_en_session PRIVATE outils externe/monocypher)
target_link_libraries(test_mise_a_jour_en_session PRIVATE plateforme_windows)
add_test(NAME mise_a_jour_en_session COMMAND test_mise_a_jour_en_session)

add_executable(test_mise_en_place tests/test_mise_en_place.c programme/mise_en_place.c programme/programmes_installes.c)
target_include_directories(test_mise_en_place PRIVATE programme)
target_link_libraries(test_mise_en_place PRIVATE plateforme_windows)
add_test(NAME mise_en_place COMMAND test_mise_en_place)

add_executable(test_texte_liaison tests/test_texte_liaison.c programme/texte_liaison.c programme/presents.c)
target_include_directories(test_texte_liaison PRIVATE programme)
target_link_libraries(test_texte_liaison PRIVATE textes plateforme_windows)
add_test(NAME texte_liaison COMMAND test_texte_liaison)

# Le test compile lui-même etat_liaison.c, pour y lire l'état publié
add_executable(test_etat_au_demarrage tests/test_etat_au_demarrage.c programme/texte_liaison.c)
target_include_directories(test_etat_au_demarrage PRIVATE programme)
target_link_libraries(test_etat_au_demarrage PRIVATE poste)
add_test(NAME etat_au_demarrage COMMAND test_etat_au_demarrage)

add_executable(test_logiciels_semblables tests/test_logiciels_semblables.c programme/logiciels_semblables.c)
target_include_directories(test_logiciels_semblables PRIVATE programme)
target_link_libraries(test_logiciels_semblables PRIVATE textes plateforme_windows wtsapi32)
add_test(NAME logiciels_semblables COMMAND test_logiciels_semblables)

add_executable(test_disposition_montree tests/test_disposition_montree.c programme/disposition_montree.c)
target_include_directories(test_disposition_montree PRIVATE programme)
target_link_libraries(test_disposition_montree PRIVATE plateforme_windows)
add_test(NAME disposition_montree COMMAND test_disposition_montree)

add_executable(test_postes_montres tests/test_postes_montres.c programme/postes_montres.c programme/texte_liaison.c)
target_include_directories(test_postes_montres PRIVATE programme ${CMAKE_CURRENT_BINARY_DIR}/genere)
target_link_libraries(test_postes_montres PRIVATE textes plateforme_windows)
add_test(NAME postes_montres COMMAND test_postes_montres)

add_executable(test_menu_dessine tests/test_menu_dessine.c programme/menu_dessine.c programme/dessin_panneau.c)
target_include_directories(test_menu_dessine PRIVATE programme)
target_link_libraries(test_menu_dessine PRIVATE user32 gdi32 dwmapi shcore advapi32 ole32 oleaut32 oleacc uuid)
add_test(NAME menu_dessine COMMAND test_menu_dessine)

add_executable(test_versions_montrees tests/test_versions_montrees.c programme/versions_montrees.c programme/texte_liaison.c)
target_include_directories(test_versions_montrees PRIVATE programme ${CMAKE_CURRENT_BINARY_DIR}/genere)
target_link_libraries(test_versions_montrees PRIVATE textes plateforme_windows)
add_test(NAME versions_montrees COMMAND test_versions_montrees)

add_executable(test_logiciels_tiers tests/test_logiciels_tiers.c programme/logiciels_tiers.c programme/licences.rc)
target_include_directories(test_logiciels_tiers PRIVATE programme externe/lz4)
target_link_libraries(test_logiciels_tiers PRIVATE user32 shell32)
add_test(NAME logiciels_tiers COMMAND test_logiciels_tiers WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

add_executable(test_fin_attente tests/test_fin_attente.c programme/fin_attente.c)
target_include_directories(test_fin_attente PRIVATE programme)
target_link_libraries(test_fin_attente PRIVATE plateforme_windows)
add_test(NAME fin_attente COMMAND test_fin_attente)

add_executable(test_diagnostic tests/test_diagnostic.c programme/diagnostic_poste.c programme/lecture_tube.c
               programme/texte_liaison.c programme/logiciels_semblables.c)
target_include_directories(test_diagnostic PRIVATE programme)
target_link_libraries(test_diagnostic PRIVATE textes plateforme_windows wtsapi32)
add_test(NAME diagnostic COMMAND test_diagnostic)

add_executable(test_textes tests/test_textes.c programme/controle_langue.c programme/essai_traduction.c)
target_link_libraries(test_textes PRIVATE textes user32 shell32 ole32 advapi32)
add_test(NAME textes COMMAND test_textes WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

add_executable(test_disposition_retenue tests/test_disposition_retenue.c)
target_link_libraries(test_disposition_retenue PRIVATE plateforme_windows)
add_test(NAME disposition_retenue COMMAND test_disposition_retenue)

add_executable(test_frappe_windows tests/test_frappe_windows.c)
target_link_libraries(test_frappe_windows PRIVATE plateforme_windows)
add_test(NAME frappe_windows COMMAND test_frappe_windows)

add_test(NAME version COMMAND partage --version)
set_tests_properties(version PROPERTIES PASS_REGULAR_EXPRESSION " ${PROJECT_VERSION} \\(protocole [0-9]+\\)")

# Essais entre deux ordinateurs et sondes, gardés dans un dépôt à part : compilés si leur répertoire est là
if(EXISTS ${CMAKE_SOURCE_DIR}/prive/CMakeLists.txt)
    add_subdirectory(prive)
endif()
