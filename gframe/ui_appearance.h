#ifndef YGO_UI_APPEARANCE_H
#define YGO_UI_APPEARANCE_H
#include <irrlicht.h>
#include <array>
#include <filesystem>
#include <string>
#include <vector>
namespace ygo {
constexpr int COMBOBOX_UI_THEME = 19000;
enum UiLabel { UI_PLAYER_LABEL=19010, UI_OPPONENT_LABEL, UI_OPPONENT_DECK,
    UI_LP_LABEL, UI_HAND_LABEL, UI_TRAINING_HELP };
struct UiPalette {
    irr::video::SColor background{0xfff5f5f7}, panel{0xffffffff}, surface{0xfff5f5f7};
    irr::video::SColor text{0xff1d1d1f}, muted{0xff6e6e73}, border{0xffdedee3};
    irr::video::SColor accent{0xff007aff}, accentHover{0xff006be0}, hover{0xffededf0};
};
// Invalid or missing external packs leave the built-in palette intact.
bool LoadUiPalette(const std::filesystem::path& path, UiPalette& palette, std::string& error);
struct UiPlacement {
    float scale=1.f;
    irr::core::recti menu, training;
    irr::core::recti Scale(const irr::core::recti& rect) const;
};
UiPlacement MinimalUiPlacement(irr::core::dimension2du viewport);
class UiAppearance {
public:
    UiAppearance(irr::gui::IGUIEnvironment* env, irr::video::IVideoDriver* driver);
    ~UiAppearance();
    void BindMenu(irr::gui::IGUIWindow* window, const std::array<irr::gui::IGUIButton*,5>& buttons);
    void BindTraining(irr::gui::IGUIWindow* window);
    void AddTrainingControl(irr::gui::IGUIElement* control, const irr::core::recti& modern);
    void AddPrimaryButton(irr::gui::IGUIButton* button);
    void Apply(bool minimal);
    bool Minimal() const { return minimal_; }
    int Selection() const;
    void SetShellVisible(bool shell);
    const UiPalette& Palette() const { return palette_; }
    void CaptureControls();
    void BindDialog(irr::gui::IGUIWindow* window);
    void BindConfirmationDialog(irr::gui::IGUIWindow* window, irr::gui::IGUIStaticText* text,
        irr::gui::IGUIButton* yes, irr::gui::IGUIButton* no);
    void SetConfirmationOrder(bool noFirst) { confirmationNoFirst_=noFirst; }
    void LayoutDialog(irr::gui::IGUIElement* window, irr::core::dimension2du viewport);
    irr::video::SColor CardListColor(irr::video::SColor classic) const;
    void DrawPanel(const irr::core::recti& rect, bool elevated=false);
    void Layout(irr::core::dimension2du viewport, const char* fontPath=nullptr);
    void DrawBackground();
private:
    struct TextStyle { irr::gui::IGUIStaticText* text; irr::video::SColor color, background; bool overrideColor, drawBackground; };
    struct Dialog { irr::gui::IGUIWindow* window; irr::core::recti classic; std::vector<std::pair<irr::gui::IGUIElement*,irr::core::recti>> controls; };
    struct ListStyle { irr::gui::IGUIListBox* list; int height; };
    struct TabStyle { irr::gui::IGUITab* tab; irr::video::SColor background, text; };
    std::vector<ListStyle> listStyles_;
    std::vector<TabStyle> tabStyles_;
    std::vector<TextStyle> textStyles_;
    std::vector<Dialog> dialogs_;
    irr::gui::IGUIWindow* confirmation_=nullptr;
    irr::gui::IGUIStaticText* confirmationText_=nullptr;
    irr::gui::IGUIButton* confirmationYes_=nullptr;
    irr::gui::IGUIButton* confirmationNo_=nullptr;
    bool confirmationNoFirst_=false;
    struct Binding { irr::gui::IGUIElement* control; irr::core::recti classic, modern; };
    void RefreshFonts(float scale, const char* path);
    irr::gui::IGUIEnvironment* env_;
    irr::video::IVideoDriver* driver_;
    irr::gui::IGUISkin* classic_;
    irr::gui::IGUISkin* modern_;
    UiPalette palette_;
    bool minimal_=false, shell_=true;
    float fontScale_=-1.f;
    std::string fontPath_;
    irr::gui::IGUIFont* body_=nullptr;
    irr::gui::IGUIFont* heading_=nullptr;
    irr::gui::IGUIWindow* menu_=nullptr;
    irr::gui::IGUIWindow* training_=nullptr;
    irr::core::dimension2di classicTrainingSize_;
    std::array<irr::gui::IGUIButton*,5> buttons_{};
    std::vector<Binding> trainingControls_;
    irr::gui::IGUIStaticText* title_=nullptr;
    irr::gui::IGUIStaticText* subtitle_=nullptr;
    irr::gui::IGUIStaticText* themeLabel_=nullptr;
    irr::gui::IGUIStaticText* trainingTitle_=nullptr;
    irr::gui::IGUIStaticText* trainingSubtitle_=nullptr;
    irr::gui::IGUIComboBox* themes_=nullptr;
};
}
#endif
