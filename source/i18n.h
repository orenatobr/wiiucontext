// The menu text in the console's language. The order of Lang is the order of the console's own
// "cafe.language" setting (and of nn::sl::Language).
#pragma once

#include <cstdint>

namespace wc {

enum class Lang : uint8_t { Ja, En, Fr, De, It, Es, Zhs, Ko, Nl, Pt, Ru, Zht, Count };

enum class Str : uint8_t {
    Uninstall,
    Move,
    Cancel,
    ConfirmInstalled, // one %s: the title name
    ConfirmHomebrew,  // one %s: the title name
    Yes,
    No,
    PickFolder,
    HomeOutside,
    FolderN, // one %d
    FolderFull,
    NoFolders,
    Protected,
    Disc,
    Unknown,
    Working,
    Done,
    Failed,
    Config,
    Hint,
    NoLayout,
    ConfirmFolder, // one %s: the folder's name and how many icons it holds
    FolderBlocked,
    Count
};

/// Which of the console's shared fonts draws this language.
enum class FontKind : uint8_t { Standard, Chinese, Korean, Taiwanese };

inline Lang langFromConfig(uint32_t value)
{
    return value < uint32_t(Lang::Count) ? Lang(value) : Lang::En;
}

inline FontKind fontFor(Lang l)
{
    switch (l) {
        case Lang::Zhs: return FontKind::Chinese;
        case Lang::Ko: return FontKind::Korean;
        case Lang::Zht: return FontKind::Taiwanese;
        default: return FontKind::Standard;
    }
}

// clang-format off
inline const char *const kText[int(Lang::Count)][int(Str::Count)] = {
    // Ja
    {"アンインストール", "フォルダに移動", "キャンセル", "%sをアンインストールしますか？", "%sをSDカードから削除しますか？",
     "はい", "いいえ", "移動先のフォルダ", "ホーム（フォルダの外）", "フォルダ %d", "このフォルダはいっぱいです。",
     "フォルダがありません。", "本体のソフトはアンインストールできません。", "ディスクにはアンインストールするものがありません。",
     "このアイコンは判別できません。", "処理中...", "完了しました。メニューを再起動します。", "うまくいきませんでした。",
     "Yのコンテキストメニュー（Wii Uメニュー）", "A: 決定    B: 戻る", "メニューのレイアウトファイルが見つかりません。", "%sの中身をすべてアンインストールして、フォルダを削除しますか？", "このフォルダには、アンインストールできないものが入っています。"},
    // En
    {"Uninstall", "Move to folder", "Cancel", "Uninstall %s?", "Delete %s from the SD card?",
     "Yes", "No", "Move to which folder?", "Home (outside folders)", "Folder %d", "That folder is full.",
     "There are no folders yet.", "System software cannot be uninstalled.", "A disc has nothing to uninstall.",
     "This icon cannot be identified.", "Working...", "Done. The menu restarts.", "It did not work.",
     "Y context menu (Wii U Menu)", "A: OK    B: Back", "The menu layout file was not found.", "Uninstall everything in %s and delete the folder?", "This folder holds items that cannot be uninstalled."},
    // Fr
    {"Désinstaller", "Déplacer dans un dossier", "Annuler", "Désinstaller %s ?", "Supprimer %s de la carte SD ?",
     "Oui", "Non", "Déplacer vers quel dossier ?", "Accueil (hors dossier)", "Dossier %d", "Ce dossier est plein.",
     "Il n'y a pas encore de dossier.", "Les logiciels système ne peuvent pas être désinstallés.", "Un disque n'a rien à désinstaller.",
     "Impossible d'identifier cette icône.", "En cours...", "Terminé. Le menu redémarre.", "Cela n'a pas fonctionné.",
     "Menu contextuel Y (menu Wii U)", "A : OK    B : Retour", "Le fichier de disposition du menu est introuvable.", "Désinstaller tout le contenu de %s et supprimer le dossier ?", "Ce dossier contient des éléments qui ne peuvent pas être désinstallés."},
    // De
    {"Deinstallieren", "In Ordner verschieben", "Abbrechen", "%s deinstallieren?", "%s von der SD-Karte löschen?",
     "Ja", "Nein", "In welchen Ordner verschieben?", "Startseite (außerhalb von Ordnern)", "Ordner %d", "Dieser Ordner ist voll.",
     "Es gibt noch keine Ordner.", "Systemsoftware kann nicht deinstalliert werden.", "Eine Disc lässt sich nicht deinstallieren.",
     "Dieses Symbol kann nicht erkannt werden.", "Wird ausgeführt...", "Fertig. Das Menü startet neu.", "Das hat nicht geklappt.",
     "Y-Kontextmenü (Wii U-Menü)", "A: OK    B: Zurück", "Die Layoutdatei des Menüs wurde nicht gefunden.", "Alles in %s deinstallieren und den Ordner löschen?", "Dieser Ordner enthält Objekte, die sich nicht deinstallieren lassen."},
    // It
    {"Disinstalla", "Sposta in una cartella", "Annulla", "Disinstallare %s?", "Eliminare %s dalla scheda SD?",
     "Sì", "No", "In quale cartella spostarlo?", "Home (fuori dalle cartelle)", "Cartella %d", "Questa cartella è piena.",
     "Non ci sono ancora cartelle.", "Il software di sistema non può essere disinstallato.", "Un disco non ha nulla da disinstallare.",
     "Impossibile riconoscere questa icona.", "Operazione in corso...", "Fatto. Il menu si riavvia.", "Non ha funzionato.",
     "Menu contestuale Y (menu Wii U)", "A: OK    B: Indietro", "File di layout del menu non trovato.", "Disinstallare tutto in %s ed eliminare la cartella?", "Questa cartella contiene elementi che non si possono disinstallare."},
    // Es
    {"Desinstalar", "Mover a una carpeta", "Cancelar", "¿Desinstalar %s?", "¿Borrar %s de la tarjeta SD?",
     "Sí", "No", "¿A qué carpeta?", "Inicio (fuera de carpetas)", "Carpeta %d", "Esa carpeta está llena.",
     "Aún no hay carpetas.", "El software del sistema no se puede desinstalar.", "Un disco no tiene nada que desinstalar.",
     "No se puede identificar este icono.", "Trabajando...", "Listo. El menú se reiniciará.", "No funcionó.",
     "Menú contextual Y (menú de Wii U)", "A: Aceptar    B: Atrás", "No se encontró el archivo de diseño del menú.", "¿Desinstalar todo lo de %s y borrar la carpeta?", "Esta carpeta contiene elementos que no se pueden desinstalar."},
    // Zhs
    {"卸载", "移动到文件夹", "取消", "卸载 %s？", "从SD卡删除 %s？",
     "是", "否", "移动到哪个文件夹？", "主页（文件夹外）", "文件夹 %d", "该文件夹已满。",
     "还没有文件夹。", "无法卸载系统软件。", "光盘没有可卸载的内容。",
     "无法识别此图标。", "处理中...", "完成。菜单将重新启动。", "操作失败。",
     "Y 键上下文菜单（Wii U 菜单）", "A：确定    B：返回", "找不到菜单布局文件。", "卸载 %s 中的全部内容并删除文件夹？", "此文件夹中有无法卸载的内容。"},
    // Ko
    {"삭제", "폴더로 이동", "취소", "%s을(를) 삭제할까요?", "SD 카드에서 %s을(를) 삭제할까요?",
     "예", "아니요", "어느 폴더로 이동할까요?", "홈 (폴더 밖)", "폴더 %d", "이 폴더는 가득 찼습니다.",
     "아직 폴더가 없습니다.", "시스템 소프트웨어는 삭제할 수 없습니다.", "디스크는 삭제할 항목이 없습니다.",
     "이 아이콘을 확인할 수 없습니다.", "처리 중...", "완료되었습니다. 메뉴가 다시 시작됩니다.", "실패했습니다.",
     "Y 컨텍스트 메뉴 (Wii U 메뉴)", "A: 확인    B: 뒤로", "메뉴 레이아웃 파일을 찾을 수 없습니다.", "%s의 모든 항목을 삭제하고 폴더도 삭제할까요?", "이 폴더에는 삭제할 수 없는 항목이 있습니다."},
    // Nl
    {"Verwijderen", "Verplaatsen naar map", "Annuleren", "%s verwijderen?", "%s van de SD-kaart wissen?",
     "Ja", "Nee", "Naar welke map verplaatsen?", "Startscherm (buiten mappen)", "Map %d", "Deze map is vol.",
     "Er zijn nog geen mappen.", "Systeemsoftware kan niet worden verwijderd.", "Een disc heeft niets om te verwijderen.",
     "Dit pictogram kan niet worden herkend.", "Bezig...", "Klaar. Het menu start opnieuw.", "Het is niet gelukt.",
     "Y-contextmenu (Wii U-menu)", "A: OK    B: Terug", "Het indelingsbestand van het menu is niet gevonden.", "Alles in %s verwijderen en de map wissen?", "Deze map bevat items die niet kunnen worden verwijderd."},
    // Pt
    {"Desinstalar", "Mover para pasta", "Cancelar", "Desinstalar %s?", "Apagar %s do cartão SD?",
     "Sim", "Não", "Mover para qual pasta?", "Início (fora das pastas)", "Pasta %d", "Essa pasta está cheia.",
     "Ainda não há pastas.", "O software do sistema não pode ser desinstalado.", "Um disco não tem nada para desinstalar.",
     "Não foi possível identificar este ícone.", "Trabalhando...", "Pronto. O menu vai reiniciar.", "Não funcionou.",
     "Menu de contexto do Y (menu do Wii U)", "A: OK    B: Voltar", "O arquivo de layout do menu não foi encontrado.", "Desinstalar tudo em %s e apagar a pasta?", "Esta pasta tem itens que não podem ser desinstalados."},
    // Ru
    {"Удалить", "Переместить в папку", "Отмена", "Удалить %s?", "Удалить %s с SD-карты?",
     "Да", "Нет", "В какую папку переместить?", "Главный экран (вне папок)", "Папка %d", "Эта папка заполнена.",
     "Папок пока нет.", "Системное ПО удалить нельзя.", "С диска нечего удалять.",
     "Не удалось определить этот значок.", "Выполняется...", "Готово. Меню перезапустится.", "Не получилось.",
     "Контекстное меню Y (меню Wii U)", "A: ОК    B: Назад", "Файл раскладки меню не найден.", "Удалить всё в %s и саму папку?", "В этой папке есть элементы, которые нельзя удалить."},
    // Zht
    {"解除安裝", "移動到資料夾", "取消", "要解除安裝 %s 嗎？", "要從SD卡刪除 %s 嗎？",
     "是", "否", "要移動到哪個資料夾？", "主畫面（資料夾外）", "資料夾 %d", "此資料夾已滿。",
     "目前還沒有資料夾。", "無法解除安裝系統軟體。", "光碟沒有可解除安裝的內容。",
     "無法辨識此圖示。", "處理中...", "完成。選單將重新啟動。", "操作失敗。",
     "Y 鍵快捷選單（Wii U 選單）", "A：確定    B：返回", "找不到選單版面配置檔案。", "要解除安裝 %s 中的全部內容並刪除資料夾嗎？", "此資料夾中有無法解除安裝的內容。"},
};
// clang-format on

/// The text for a language; English when the language or the string is missing.
inline const char *tr(Lang lang, Str s)
{
    const int l = int(lang) < int(Lang::Count) ? int(lang) : int(Lang::En);
    const char *text = int(s) < int(Str::Count) ? kText[l][int(s)] : nullptr;
    return text != nullptr && text[0] != '\0' ? text : kText[int(Lang::En)][int(s) < int(Str::Count) ? int(s) : 0];
}

} // namespace wc
