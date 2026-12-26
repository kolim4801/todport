/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "render/world_view.h"
#include "render/render.h"
#include "platform/platform.h"
#include "vfs/vfs_hash.h"

#include <ctype.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(TOD_HAVE_PTHREAD)
#include <pthread.h>
#endif

#if (defined(__ARM_NEON) || defined(__aarch64__)) && !defined(__BIG_ENDIAN__)
#include <arm_neon.h>
#endif
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

static size_t wv_frame_hash_slot(uint64_t key)
{
    return (size_t)((key ^ (key >> 17) ^ (key >> 33)) * UINT64_C(11400714819323198485)) & (TOD_WV_FRAME_HASH_CAP - 1u);
}

static void wv_frame_hash_rebuild(tod_world_view *wv)
{
    for (size_t i = 0; i < TOD_WV_FRAME_HASH_CAP; ++i)
        wv->frame_hash[i] = -1;
    for (size_t i = 0; i < TOD_WV_FRAME_CACHE_SLOTS; ++i) {
        if (!wv->frames[i].used) continue;
        size_t pos = wv_frame_hash_slot(wv->frames[i].key);
        while (wv->frame_hash[pos] >= 0)
            pos = (pos + 1u) & (TOD_WV_FRAME_HASH_CAP - 1u);
        wv->frame_hash[pos] = (int16_t)i;
    }
}

static bool wv_load_s8_img(const tod_vfs *vfs, const char *s8_path,
                           const char *pal_path, uint16_t frame, tod_s8_image *dst)
{
    if (!vfs || !s8_path || !dst)
        return false;
    tod_s8 *s8 = NULL;
    if (tod_s8_load_vfs(vfs, s8_path, &s8) != TOD_S8_OK)
        return false;
    tod_s8_palette pal;
    bool has_pal = false;
    if (pal_path && *pal_path) {
        tod_s8 *ps8 = NULL;
        if (tod_s8_load_vfs(vfs, pal_path, &ps8) == TOD_S8_OK) {
            has_pal = tod_s8_palette_get(ps8, 0, &pal);
            tod_s8_free(ps8);
        }
    }
    bool ok = frame < tod_s8_frame_count(s8) &&
              tod_s8_decode_frame(s8, frame, has_pal ? &pal : NULL, false, dst) == TOD_S8_OK;
    tod_s8_free(s8);
    if (!ok)
        tod_s8_image_free(dst);
    return ok;
}

static void wv_ui_free(tod_wv_ui_art *ui)
{
    if (!ui)
        return;
    tod_s8_image_free(&ui->title_bg);
    tod_s8_image_free(&ui->title_logo);
    tod_s8_image_free(&ui->hud_bg);
    tod_s8_image_free(&ui->dark_hud_bg);
    for (size_t i = 0; i < 4; ++i) {
        tod_s8_image_free(&ui->life_orb[i]);
        tod_s8_image_free(&ui->mana_orb[i]);
        tod_s8_image_free(&ui->dark_life_orb[i]);
        tod_s8_image_free(&ui->dark_mana_orb[i]);
        tod_s8_image_free(&ui->hilite[i]);
        tod_s8_image_free(&ui->belt_jars[i]);
        tod_s8_image_free(&ui->teleport_tabs[i]);
    }
    tod_s8_image_free(&ui->life_rings);
    tod_s8_image_free(&ui->mana_rings);
    tod_s8_image_free(&ui->play_btn);
    tod_s8_image_free(&ui->spell_btn);
    for (size_t i = 0; i < TOD_SPELL_COUNT; ++i)
        tod_s8_image_free(&ui->spell_btns[i]);
    tod_s8_image_free(&ui->tactic_blank);
    for (size_t i = 0; i < 2; ++i) {
        tod_s8_image_free(&ui->btn_daimyo[i]);
        tod_s8_image_free(&ui->btn_stats[i]);
        tod_s8_image_free(&ui->btn_inv[i]);
        tod_s8_image_free(&ui->btn_taskbar[i]);
        tod_s8_image_free(&ui->btn_switch_wpn[i]);
    }
    tod_s8_image_free(&ui->task_frame);
    for (size_t i = 0; i < 5; ++i)
        tod_s8_image_free(&ui->task_icons[i]);
    tod_s8_image_free(&ui->mini_hp);
    tod_s8_image_free(&ui->mini_ki);
    tod_s8_image_free(&ui->pot_hp);
    tod_s8_image_free(&ui->pot_ki);
    for (size_t i = 0; i < 7; ++i) {
        tod_s8_image_free(&ui->cmd_rings[i]);
        tod_s8_image_free(&ui->class_names[i]);
        tod_s8_image_free(&ui->heads[i][0]);
        tod_s8_image_free(&ui->heads[i][1]);
    }
    tod_s8_image_free(&ui->enemy_bar_frame);
    tod_s8_image_free(&ui->enemy_bar_fill);
    tod_s8_image_free(&ui->cursor_game);
    tod_s8_image_free(&ui->cursor_attack);
    tod_s8_image_free(&ui->cursor_hammer);
    tod_s8_image_free(&ui->cursor_quest);
    tod_s8_image_free(&ui->cursor_tao);
    tod_s8_image_free(&ui->cursor_warlord);
    tod_s8_image_free(&ui->inv_bg);
    tod_s8_image_free(&ui->inv_hl);
    tod_s8_image_free(&ui->stats_bg);
    tod_s8_image_free(&ui->teleport_bg);
    tod_s8_image_free(&ui->teleport_icon_citadel);
    tod_s8_image_free(&ui->dialog_big);
    tod_s8_image_free(&ui->shogun_frame);
    tod_s8_image_free(&ui->dialog_med);
    tod_s8_image_free(&ui->prv_nxt_frame);
    tod_s8_image_free(&ui->btn_prev);
    tod_s8_image_free(&ui->btn_next);
    tod_s8_image_free(&ui->btn_blacksmith);
    tod_s8_image_free(&ui->btn_priest);
    tod_s8_image_free(&ui->btn_cancel_l);
    tod_s8_image_free(&ui->btn_cancel_r);
    tod_s8_image_free(&ui->btn_edit);
    tod_s8_image_free(&ui->inv_wpn_katana);
    tod_s8_image_free(&ui->inv_wpn_bow);
    tod_s8_image_free(&ui->inv_wpn_staff);
    tod_s8_image_free(&ui->inv_arm_cloth);
    tod_s8_image_free(&ui->loot_gold);
    tod_s8_image_free(&ui->loot_hp);
    tod_s8_image_free(&ui->loot_ki);
    tod_s8_image_free(&ui->loot_katana);
    tod_s8_image_free(&ui->loot_armor);
    tod_s8_image_free(&ui->loot_bow);
    tod_s8_image_free(&ui->loot_helm);
    tod_s8_image_free(&ui->loot_component);
    tod_s8_image_free(&ui->loot_waystone);
    tod_s8_image_free(&ui->loot_uber);
    tod_s8_image_free(&ui->loot_antidote);
    tod_s8_image_free(&ui->loot_restorative);
    tod_s8_image_free(&ui->btn_quest_notify[0]);
    tod_s8_image_free(&ui->btn_quest_notify[1]);
    tod_s8_image_free(&ui->automap_team[0]);
    tod_s8_image_free(&ui->automap_team[1]);
    ui->loaded = false;
}

static void wv_ui_load(tod_wv_ui_art *ui, const tod_vfs *vfs)
{
    static const char *const spell_paths[TOD_SPELL_COUNT] = {
        "Interface/SpellButtons/Fire/ANIM_FireBall/FireBolt1.s8",
        "Interface/SpellButtons/Fire/ANIM_FireBolt/FireBall1.s8",
        "Interface/SpellButtons/Fire/ANIM_FireRing/FireISpiral1.s8",
        "Interface/SpellButtons/Fire/ANIM_FlameWall/FireWall1.s8",
        "Interface/SpellButtons/Water/ANIM_IceBall/IceBolt1.s8",
        "Interface/SpellButtons/Water/ANIM_IceFreeze/IceFreeze1.s8",
        "Interface/SpellButtons/Water/ANIM_WaterShield/WaterShield1.s8",
        "Interface/SpellButtons/Earth/ANIM_LavaBall/LavaBall1.s8",
        "Interface/SpellButtons/Earth/ANIM_LavaWall/LavaWall1.s8",
        "Interface/SpellButtons/Earth/ANIM_EarthGuardian/EarthGuard1.s8",
        "Interface/SpellButtons/Lightning/ANIM_LightningBolt/LightBolt1.s8",
        "Interface/SpellButtons/Lightning/ANIM_ChainLightning/ChainLight1.s8",
        "Interface/SpellButtons/Water/ANIM_WaterHeal/WaterHeal1.s8",
        "Interface/SpellButtons/Water/ANIM_KiShield/KiShield1.s8",
        "Interface/SpellButtons/Water/ANIM_WaterReflection/WaterReflect1.s8",
        "Interface/SpellButtons/Water/ANIM_Terror/Terror1.s8",
        "Interface/SpellButtons/Fire/ANIM_FireSpiral/FireIRing1.s8",
        "Interface/SpellButtons/Water/ANIM_WaterWave/WaterWave1.s8",
        "Interface/SpellButtons/Earth/ANIM_EarthSpears/EarthSpears1.s8",
        "Interface/SpellButtons/Lightning/ANIM_LightningWave/LightWave1.s8",
        "Interface/SpellButtons/Water/ANIM_HealLeech/HealLeech1.s8",
        "Interface/SpellButtons/Earth/ANIM_Kileech/Kileech1.s8",
        "Interface/SpellButtons/Lightning/ANIM_DoubleMelee/DoublMelee1.s8",
        "Interface/SpellButtons/Earth/ANIM_Armor/Armor1.s8",
    };
    static const char *const ring_paths[7] = {
        "Interface/CommanderIndicator/ANIM_Leader/Ring_Leadr0.s8",
        "Interface/CommanderIndicator/ANIM_Swordsman/Ring_Swordmn0.s8",
        "Interface/CommanderIndicator/ANIM_Archer/Ring_Archr0.s8",
        "Interface/CommanderIndicator/ANIM_Wizard/Ring_Mage0.s8",
        "Interface/CommanderIndicator/ANIM_Berserker/Ring_Bezerkr0.s8",
        "Interface/CommanderIndicator/ANIM_Brick/Ring_Brick0.s8",
        "Interface/CommanderIndicator/ANIM_Ninja/Ring_Ninja0.s8",
    };
    static const char *const class_dirs[7] = { "Leader", "Swordsman", "Archer", "Wizard", "Berserker", "Brick", "Ninja" };
    static const char *const class_files[7] = {"LeadrName", "SwordmnName", "ArcherName", "MageName", "BezerkrName", "BrickName", "NinjaName"};
    static const char *const hilite_names[4] = {
        "Interface/PlayInterface/BckGrnd/HiLiteColorFrames/YellowFrame.s8",
        "Interface/PlayInterface/BckGrnd/HiLiteColorFrames/BlueFrame.s8",
        "Interface/PlayInterface/BckGrnd/HiLiteColorFrames/GreenFrame.s8",
        "Interface/PlayInterface/BckGrnd/HiLiteColorFrames/RedFrame.s8"
    };
    static const char *const jar_names[4] = {
        "Interface/PlayInterface/ANIM_Jar1/Jar1_1.s8",
        "Interface/PlayInterface/ANIM_Jar2/Jar2_1.s8",
        "Interface/PlayInterface/ANIM_Jar3/Jar3_1.s8",
        "Interface/PlayInterface/ANIM_Jar4/Jar4_1.s8"
    };
    static const char *const task_names[5] = {
        "Interface/PlayInterface/TaskBar/ANIM_Chat/Chat00.s8",
        "Interface/PlayInterface/TaskBar/ANIM_Commands/Commads00.s8",
        "Interface/PlayInterface/TaskBar/ANIM_Spell/Spell00.s8",
        "Interface/PlayInterface/TaskBar/ANIM_Automap/Map0.s8",
        "Interface/PlayInterface/TaskBar/ANIM_Quest/Quest00.s8"
    };
    static const char *const tele_tabs[4] = {
        "Interface/Teleport/ANIM_Part1/Part10.s8",
        "Interface/Teleport/ANIM_Part2/Part20.s8",
        "Interface/Teleport/ANIM_Part3/Part30.s8",
        "Interface/Teleport/ANIM_Part4/Part40.s8"
    };
    static const char *const head_classes[7] = {
        "Leader", "Swordsman", "Archer", "Wizard", "Brick", "Ninja", "Berserker"
    };

    if (!vfs || !ui)
        return;
    for (size_t i = 0; i < TOD_SPELL_COUNT; ++i)
        wv_load_s8_img(vfs, spell_paths[i], NULL, 0, &ui->spell_btns[i]);
    for (size_t i = 0; i < 7; ++i) {
        char path[128], pal[128];
        snprintf(pal, sizeof pal, "Interface/CommanderIndicator/ANIM_%s/PAL_SourceDisk.s8", class_dirs[i]);
        wv_load_s8_img(vfs, ring_paths[i], pal, 0, &ui->cmd_rings[i]);
        snprintf(path, sizeof path, "Interface/SamuraiNames/%s/%s.s8", class_dirs[i], class_files[i]);
        snprintf(pal, sizeof pal, "Interface/SamuraiNames/%s/PAL_SamNames.s8", class_dirs[i]);
        wv_load_s8_img(vfs, path, pal, 0, &ui->class_names[i]);
    }
    wv_load_s8_img(vfs, "Interface/StartScreen/Background/Background.s8", "Interface/StartScreen/Background/PAL_Background.s8", 0, &ui->title_bg);
    wv_load_s8_img(vfs, "Interface/StartScreen/ANIM_ToDLogo/TOD0020.s8", "Interface/StartScreen/ANIM_ToDLogo/PAL_Logo.s8", 0, &ui->title_logo);
    wv_load_s8_img(vfs, "Interface/PlayInterface/BckGrnd/Background.s8",
                   "Interface/PlayInterface/BckGrnd/PAL_Interface.s8", 0, &ui->hud_bg);
    wv_load_s8_img(vfs, "Interface/DarkInterface/PlayInterface/BckGrnd/Background.s8", NULL, 0, &ui->dark_hud_bg);
    for (uint16_t f = 0; f < 4; ++f) {
        wv_load_s8_img(vfs, "Interface/PlayInterface/ANIM_LIFE/Life00.s8", NULL, f, &ui->life_orb[f]);
        wv_load_s8_img(vfs, "Interface/PlayInterface/ANIM_MANA/Mana00.s8", NULL, f, &ui->mana_orb[f]);
        wv_load_s8_img(vfs, "Interface/DarkInterface/PlayInterface/ANIM_LIFE/Life00.s8",
                       "Interface/DarkInterface/PlayInterface/ANIM_LIFE/PAL_LIFE.s8", f, &ui->dark_life_orb[f]);
        wv_load_s8_img(vfs, "Interface/DarkInterface/PlayInterface/ANIM_Mana/Mana00.s8",
                       "Interface/DarkInterface/PlayInterface/ANIM_Mana/PAL_MANA.s8", f, &ui->dark_mana_orb[f]);
        wv_load_s8_img(vfs, hilite_names[f],
                       "Interface/PlayInterface/BckGrnd/HiLiteColorFrames/PAL_HiCOLRFRMS.s8", 0, &ui->hilite[f]);
        wv_load_s8_img(vfs, jar_names[f], NULL, 0, &ui->belt_jars[f]);
        wv_load_s8_img(vfs, tele_tabs[f], NULL, 0, &ui->teleport_tabs[f]);
    }
    wv_load_s8_img(vfs, "Interface/PlayInterface/Rings/LifeRings.s8",
                   "Interface/PlayInterface/Rings/PAL_Rings.s8", 0, &ui->life_rings);
    wv_load_s8_img(vfs, "Interface/PlayInterface/Rings/ManaRings.s8",
                   "Interface/PlayInterface/Rings/PAL_Rings.s8", 0, &ui->mana_rings);
    wv_load_s8_img(vfs, "Interface/PlayInterface/Buttons/ANIM_PlayButton/PlayBtn1.s8", NULL, 0, &ui->play_btn);
    wv_load_s8_img(vfs, "Interface/SpellButtons/Fire/ANIM_FireBolt/FireBall1.s8", NULL, 0, &ui->spell_btn);
    wv_load_s8_img(vfs, "Interface/PlayBook/TacticButtons/ANIM_Blank/Blank0.s8", NULL, 0, &ui->tactic_blank);
    for (uint16_t f = 0; f < 2; ++f) {
        wv_load_s8_img(vfs, "Interface/GeneralButtons/ANIM_Warlord/Warlord1.s8", NULL, f, &ui->btn_daimyo[f]);
        wv_load_s8_img(vfs, "Interface/GeneralButtons/ANIM_CharStats/CharStats0.s8", NULL, f, &ui->btn_stats[f]);
        wv_load_s8_img(vfs, "Interface/GeneralButtons/ANIM_Inventory/Inventry0.s8", NULL, f, &ui->btn_inv[f]);
        wv_load_s8_img(vfs, "Interface/GeneralButtons/ANIM_Taskbar/Taskbar1.s8", NULL, f, &ui->btn_taskbar[f]);
        wv_load_s8_img(vfs, "Interface/GeneralButtons/ANIM_SwitchWpn/SwtchWpn1.s8", NULL, f, &ui->btn_switch_wpn[f]);
    }
    wv_load_s8_img(vfs, "Interface/PlayInterface/TaskBar/TaskFrame.s8",
                   "Interface/PlayInterface/TaskBar/PAL_Task.s8", 0, &ui->task_frame);
    for (size_t i = 0; i < 5; ++i)
        wv_load_s8_img(vfs, task_names[i], NULL, 0, &ui->task_icons[i]);
    wv_load_s8_img(vfs, "Interface/PlayInterface/LifeBar/LifeBar.s8",
                   "Interface/PlayInterface/LifeBar/PAL_LifeBar.s8", 0, &ui->mini_hp);
    wv_load_s8_img(vfs, "Interface/PlayInterface/ManaBar/ManaBar.s8",
                   "Interface/PlayInterface/ManaBar/PAL_ManaBar.s8", 0, &ui->mini_ki);
    wv_load_s8_img(vfs, "Items/Inventory/Potions/Health/HealthPo_S.s8",
                   "Items/Inventory/Potions/Health/PAL_HEALTH.s8", 0, &ui->pot_hp);
    wv_load_s8_img(vfs, "Items/Inventory/Potions/Ki/KiPotion_S.s8",
                   "Items/Inventory/Potions/Ki/PAL_KI.s8", 0, &ui->pot_ki);
    for (size_t c = 0; c < 7; ++c) {
        char path[96];
        snprintf(path, sizeof path, "Characters/%s/Head/ANIM_Castle01/Head.s8", head_classes[c]);
        wv_load_s8_img(vfs, path, NULL, 0, &ui->heads[c][0]);
        wv_load_s8_img(vfs, path, NULL, 1, &ui->heads[c][1]);
    }
    wv_load_s8_img(vfs, "Interface/EnemyLifeBar/LifeBarFrame.s8",
                   "Interface/EnemyLifeBar/PAL_EnemyLife.s8", 0, &ui->enemy_bar_frame);
    wv_load_s8_img(vfs, "Interface/EnemyLifeBar/ANIM_LifeBar/LifeBar1.s8", NULL, 0, &ui->enemy_bar_fill);
    wv_load_s8_img(vfs, "Interface/Cursors/ANIM_GameCursor/GameCursor.s8", NULL, 0, &ui->cursor_game);
    wv_load_s8_img(vfs, "Interface/Cursors/ANIM_Attack/000.s8", "Interface/Cursors/PAL_Cursors.s8", 0, &ui->cursor_attack);
    wv_load_s8_img(vfs, "Interface/Cursors/ANIM_HammerCursor/HammrCursor.s8", "Interface/Cursors/PAL_Cursors.s8", 0, &ui->cursor_hammer);
    wv_load_s8_img(vfs, "Interface/Cursors/ANIM_QuestnMark/QMcursor.s8", "Interface/Cursors/PAL_Cursors.s8", 0, &ui->cursor_quest);
    wv_load_s8_img(vfs, "Interface/Cursors/ANIM_TaoSymbol/TaoSymbol.s8", "Interface/Cursors/PAL_Cursors.s8", 0, &ui->cursor_tao);
    wv_load_s8_img(vfs, "Interface/Cursors/ANIM_WarLordCursor/WarlordCursor.s8", "Interface/Cursors/PAL_Cursors.s8", 0, &ui->cursor_warlord);
    wv_load_s8_img(vfs, "Interface/PlayInventory/background.s8",
                   "Interface/PlayInventory/PAL_inventory.s8", 0, &ui->inv_bg);
    wv_load_s8_img(vfs, "Interface/PlayInventory/HighlightFrame/HighlightFrame.s8",
                   "Interface/PlayInventory/HighlightFrame/PAL_HghlghtFrm.s8", 0, &ui->inv_hl);
    wv_load_s8_img(vfs, "Interface/CharacterStats/Background.s8",
                   "Interface/CharacterStats/PAL_STATS.s8", 0, &ui->stats_bg);
    wv_load_s8_img(vfs, "Interface/Teleport/Background.s8",
                   "Interface/Teleport/PAL_Teleport.s8", 0, &ui->teleport_bg);
    wv_load_s8_img(vfs, "Interface/Teleport/TeleButtons/ANIM_Citadels/Citadel0.s8", NULL, 0,
                   &ui->teleport_icon_citadel);
    wv_load_s8_img(vfs, "Interface/DialogBoxes/BigBox.s8",
                   "Interface/DialogBoxes/PAL_DIABOX.s8", 0, &ui->dialog_big);
    wv_load_s8_img(vfs, "Interface/Shogun/Frame.s8",
                   "Interface/Shogun/PAL_SHOGUN.s8", 0, &ui->shogun_frame);
    wv_load_s8_img(vfs, "Interface/DialogBoxes/MedBox.s8",
                   "Interface/DialogBoxes/PAL_DIABOX.s8", 0, &ui->dialog_med);
    wv_load_s8_img(vfs, "Interface/GeneralButtons/PrvNxtBttn/Frame.s8",
                   "Interface/GeneralButtons/PrvNxtBttn/PAL_PrvNxtBttn.s8", 0, &ui->prv_nxt_frame);
    wv_load_s8_img(vfs, "Interface/GeneralButtons/PrvNxtBttn/ANIM_Previous/Pevious1.s8", NULL, 0, &ui->btn_prev);
    wv_load_s8_img(vfs, "Interface/GeneralButtons/PrvNxtBttn/ANIM_Next/Next1.s8", NULL, 0, &ui->btn_next);
    wv_load_s8_img(vfs, "Interface/GeneralButtons/ANIM_BlackSmith/BlackSmith00.s8", NULL, 0, &ui->btn_blacksmith);
    wv_load_s8_img(vfs, "Interface/GeneralButtons/ANIM_Priest/Priest00.s8", NULL, 0, &ui->btn_priest);
    wv_load_s8_img(vfs, "Interface/GeneralButtons/ANIM_Cancel_Lft/CancelLft00.s8", NULL, 0, &ui->btn_cancel_l);
    wv_load_s8_img(vfs, "Interface/GeneralButtons/ANIM_Cancel_Rt/CancelRt00.s8", NULL, 0, &ui->btn_cancel_r);
    wv_load_s8_img(vfs, "Interface/CharacterStats/ANIM_Edit/Edit0.s8",
                   "Interface/CharacterStats/ANIM_Edit/PAL_EDBUT.s8", 0, &ui->btn_edit);
    wv_load_s8_img(vfs, "Items/Inventory/Weapons/Sword/Medium/Katana/Katana_N.s8",
                   "Items/Inventory/Weapons/Sword/Medium/Katana/PAL_KATANA.s8", 0, &ui->inv_wpn_katana);
    wv_load_s8_img(vfs, "Items/Inventory/Weapons/Bow/BambooBow/YanagiBow_N.s8",
                   "Items/Inventory/Weapons/Bow/BambooBow/PAL_BAMBOBOW.s8", 0, &ui->inv_wpn_bow);
    wv_load_s8_img(vfs, "Items/Inventory/Weapons/Polearm/JumonjiYari/JuYari_N.s8",
                   "Items/Inventory/Weapons/Polearm/JumonjiYari/PAL_JUYARI.s8", 0, &ui->inv_wpn_staff);
    wv_load_s8_img(vfs, "Items/Inventory/Armors/ArmorBody/ArmorBodyLt/LacquerCloth/LacqCloth_N.s8",
                   "Items/Inventory/Armors/ArmorBody/ArmorBodyLt/LacquerCloth/PAL_LACQRCLTH.s8", 0, &ui->inv_arm_cloth);
    wv_load_s8_img(vfs, "Items/Flippies/Treasure/Gold/ANIM_Gold/goldpieces0000.s8",
                   "Items/Flippies/Treasure/Gold/ANIM_Gold/PAL_Gold.s8", 0, &ui->loot_gold);
    wv_load_s8_img(vfs, "Items/Flippies/Potions/Health/ANIM_Health/potion0002.s8",
                   "Items/Flippies/Potions/Health/ANIM_Health/PAL_HEALTH.s8", 0, &ui->loot_hp);
    wv_load_s8_img(vfs, "Items/Flippies/Potions/Ki/ANIM_Ki/superhealpotion0002.s8",
                   "Items/Flippies/Potions/Ki/ANIM_Ki/PAL_SUPRHEAL.s8", 0, &ui->loot_ki);
    wv_load_s8_img(vfs, "Items/Flippies/Weapons/Sword/Long/ANIM_Katana/Katana0000.s8",
                   "Items/Flippies/Weapons/Sword/Long/ANIM_Katana/PAL_Katana.s8", 0, &ui->loot_katana);
    wv_load_s8_img(vfs, "Items/Flippies/Armors/ArmorBody/ArmorBodyMed/ANIM_ArmorMed/ArmorMed0000.s8",
                   "Items/Flippies/Armors/ArmorBody/ArmorBodyMed/ANIM_ArmorMed/PAL_ArmorMed.s8", 0, &ui->loot_armor);
    wv_load_s8_img(vfs, "Items/Flippies/Weapons/Bow/ANIM_Bow/bow0000.s8",
                   "Items/Flippies/Weapons/Bow/ANIM_Bow/PAL_BOW.s8", 0, &ui->loot_bow);
    wv_load_s8_img(vfs, "Items/Flippies/Armors/Helmets/HelmetsMed/ANIM_HelmMed/Helm0002.s8",
                   "Items/Flippies/Armors/Helmets/HelmetsMed/ANIM_HelmMed/PAL_helmet.s8", 0, &ui->loot_helm);
    wv_load_s8_img(vfs, "Items/Flippies/Treasure/Gem/ANIM_Quartz/quartz0000.s8",
                   "Items/Flippies/Treasure/Gem/ANIM_Quartz/PAL_Quartz.s8", 0, &ui->loot_component);
    wv_load_s8_img(vfs, "Items/Flippies/Treasure/Gem/ANIM_Pstone/Pstone0000.s8",
                   "Items/Flippies/Treasure/Gem/ANIM_Pstone/PAL_Pstone.s8", 0, &ui->loot_waystone);
    wv_load_s8_img(vfs, "Items/Flippies/Components/ANIM_qu08hell/Hellfire0000.s8",
                   "Items/Flippies/Components/ANIM_qu08hell/PAL_Hellfire.s8", 0, &ui->loot_uber);
    wv_load_s8_img(vfs, "Items/Flippies/Potions/Antidote/ANIM_Antidote/Anitdote0000.s8",
                   "Items/Flippies/Potions/Antidote/ANIM_Antidote/PAL_Antidote.s8", 0, &ui->loot_antidote);
    wv_load_s8_img(vfs, "Items/Flippies/Potions/Restorative/ANIM_RestorePot/Restorepot0000.s8",
                   "Items/Flippies/Potions/Restorative/ANIM_RestorePot/PAL_Restorepot.s8", 0, &ui->loot_restorative);
    wv_load_s8_img(vfs, "Interface/Quests/NotifyButtons/ANIM_QuestStrategic/Quest0.s8",
                   "Interface/Quests/NotifyButtons/PAL_NOTFYBUTS.s8", 0, &ui->btn_quest_notify[0]);
    wv_load_s8_img(vfs, "Interface/Quests/NotifyButtons/ANIM_QuestStrategic/Quest0.s8",
                   "Interface/Quests/NotifyButtons/PAL_NOTFYBUTS.s8", 1, &ui->btn_quest_notify[1]);
    wv_load_s8_img(vfs, "Interface/Automap/ANIM_Characters/000 - Team.s8",
                   "Interface/Automap/ANIM_Characters/PAL_Characters.s8", 0, &ui->automap_team[0]);
    wv_load_s8_img(vfs, "Interface/Automap/ANIM_Characters/000 - Team.s8",
                   "Interface/Automap/ANIM_Characters/PAL_Characters.s8", 1, &ui->automap_team[1]);
    bool hud_ok = ui->hud_bg.rgba && ui->life_orb[0].rgba && ui->mana_orb[0].rgba &&
                  ui->life_rings.rgba && ui->mana_rings.rgba && ui->btn_daimyo[0].rgba &&
                  ui->btn_stats[0].rgba && ui->btn_inv[0].rgba && ui->btn_taskbar[0].rgba &&
                  ui->heads[0][0].rgba;
    ui->loaded = hud_ok;
    /* Optional title art remains usable when the gameplay HUD is incomplete. */
}

static void wv_reset_level(tod_world_view *wv)
{
    wv->bg_valid = false;
    wv->bg_static_valid = false;
    memset(wv->particles, 0, sizeof wv->particles);
    memset(wv->ftext, 0, sizeof wv->ftext);
    wv->ftext_primed = false;
    wv->ftext_last_tick = UINT64_MAX;
    wv->cutaway_count = 0;
    wv->cutaway_tick_valid = false;
    wv->smooth_cam_valid = false;
    wv->view_cam_valid = false;
    wv->orb_smooth_valid = false;
    wv->vfx_last_tick = UINT64_MAX;
    wv->interp_valid = false;
    for (size_t i = 0; i < wv->rex_count; ++i)
        tod_world_rex_free(&wv->rexes[i].rex);
    for (size_t i = 0; i < TOD_WV_FRAME_CACHE_SLOTS; ++i)
        tod_s8_image_free(&wv->frames[i].img);
    memset(wv->rexes, 0, sizeof wv->rexes);
    memset(wv->frames, 0, sizeof wv->frames);
    wv_frame_hash_rebuild(wv);
    wv->rex_count = wv->rex_bytes = wv->frame_bytes = 0;
    for (size_t i = 0; i < TOD_WORLD_MAX_LEX_RES; ++i)
        wv->lex_res_rex[i] = wv->lex_res_entry[i] = UINT16_MAX;
    tod_world_map_free(&wv->automap);
    wv->has_automap = false;
}

void tod_world_view_set_classic(tod_world_view *wv, bool classic)
{
    if (!wv) return;
    wv->smooth_cam_valid = false;
    wv->orb_smooth_valid = false;
    if (classic && !wv->classic_mode) {
        memset(wv->particles, 0, sizeof wv->particles);
        wv->cutaway_count = 0;
        wv->interp_valid = false;
    }
    wv->classic_mode = classic;
}

static void wv_free_char(tod_wv_char_entry *entry)
{
    for (size_t i = 0; i < 5; ++i)
        tod_s8_free(entry->clips[i]);
    memset(entry, 0, sizeof *entry);
}

int tod_world_view_init(tod_world_view *wv, const tod_vfs *vfs)
{
    if (!wv)
        return -1;
    memset(wv, 0, sizeof *wv);
    wv->interp_alpha = 1.0f;
    wv->vfs = vfs;
    wv->mouse_x = -1;
    wv->mouse_y = -1;
    for (size_t i = 1; i < TOD_GAME_PARTY; ++i)
        wv->prompt_state.seat_owner[i] = -1;
    wv_reset_level(wv);
    if (tod_font_load_vfs(&wv->font, vfs, "Fonts/ANIM_Console/000.s8") != 0)
        return -1;
    if ((wv->font.glyph_h > 8 || wv->font.glyph_w > 6) &&
        tod_font_init_builtin(&wv->compact_font) != 0) {
        tod_font_free(&wv->font);
        return -1;
    }
    if (vfs) {
        static const char *const ui_font_paths[] = {
            "Fonts/ANIM_ToolTip/000.s8",
            "Fonts/ANIM_AndySmall/000.s8",
            "Fonts/ANIM_GameFont/000.s8"
        };
        for (size_t i = 0; i < sizeof(ui_font_paths) / sizeof(ui_font_paths[0]); ++i) {
            const char *p = ui_font_paths[i];
            if (tod_vfs_exists(vfs, p)) {
                tod_font_load_vfs(&wv->ui_font, vfs, p);
                if (wv->ui_font.alpha && wv->ui_font.glyph_h > 8) {
                    wv->has_ui_font = true;
                    break;
                }
                tod_font_free(&wv->ui_font);
            }
        }
        wv_ui_load(&wv->ui, vfs);
    }
    return 0;
}

static void wv_light_pool_destroy(void *ptr);

void tod_world_view_shutdown(tod_world_view *wv)
{
    if (!wv)
        return;
    wv_reset_level(wv);
    for (size_t i = 0; i < TOD_WV_MAX_CHAR_CACHE; ++i)
        wv_free_char(&wv->chars[i]);
    wv_ui_free(&wv->ui);
    tod_font_free(&wv->compact_font);
    tod_font_free(&wv->ui_font);
    tod_font_free(&wv->font);
    wv_light_pool_destroy(wv->light_pool);
    free(wv->light_grid);
    tod_canvas_free(&wv->bg_cache);
    free(wv->draw_queue);
    free(wv->bg_dynamic_ns);
    free(wv->sprite_bounds);
    free(wv->topo_adj);
    free(wv->topo_indeg);
    free(wv->topo_order);
    free(wv->topo_done);
    free(wv->topo_out);
    free(wv->credits_text);
    memset(wv, 0, sizeof *wv);
}

static uint64_t wv_identity_tag(const char *id, size_t id_cap,
                                const char *name, size_t name_cap,
                                bool hostile, bool alive)
{
    uint8_t data[130];
    size_t n = 0;
    for (size_t i = 0; i < id_cap && id[i]; ++i)
        data[n++] = (uint8_t)id[i];
    data[n++] = 0;
    for (size_t i = 0; i < name_cap && name[i]; ++i)
        data[n++] = (uint8_t)name[i];
    data[n++] = (uint8_t)((hostile ? 1u : 0u) | (alive ? 2u : 0u));
    return tod_fnv1a64(data, n);
}

static uint64_t wv_hero_tag(const tod_game_hero *hero)
{
    return wv_identity_tag(hero->id, sizeof hero->id, hero->display_name,
                           sizeof hero->display_name, false, hero->alive);
}

static uint64_t wv_actor_tag(const tod_game_actor *actor)
{
    return wv_identity_tag(actor->id, sizeof actor->id, actor->display_name,
                           sizeof actor->display_name, actor->hostile, actor->alive);
}

static uint64_t wv_proj_tag(const tod_game_proj *p)
{
    tod_hasher h;
    tod_hasher_init(&h);
    tod_hasher_u8(&h, p->from_party ? 1u : 0u);
    tod_hasher_u8(&h, p->owner_hero);
    tod_hasher_u8(&h, p->element);
    tod_hasher_u64(&h, (uint64_t)p->vx);
    tod_hasher_u64(&h, (uint64_t)p->vy);
    return tod_hasher_digest(&h);
}

void tod_world_view_capture_prev(tod_world_view *wv, const tod_game *g)
{
    if (!wv || !g) return;
    wv->prev_cam_x = (int32_t)g->cam_x; wv->prev_cam_y = (int32_t)g->cam_y;
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
        wv->prev_hero_x[i] = g->party[i].x; wv->prev_hero_y[i] = g->party[i].y;
        wv->prev_hero_tag[i] = wv_hero_tag(&g->party[i]);
    }
    wv->prev_actor_count = g->actor_count;
    for (size_t i = 0; i < TOD_GAME_MAX_ACTORS; ++i) {
        wv->prev_actor_x[i] = g->actors[i].x; wv->prev_actor_y[i] = g->actors[i].y;
        wv->prev_actor_active[i] = g->actors[i].active ? 1u : 0u;
        wv->prev_actor_tag[i] = wv_actor_tag(&g->actors[i]);
    }
    for (size_t i = 0; i < TOD_GAME_MAX_PROJ; ++i) {
        wv->prev_proj_x[i] = g->projs[i].x; wv->prev_proj_y[i] = g->projs[i].y;
        wv->prev_proj_active[i] = g->projs[i].active;
        wv->prev_proj_ttl[i] = g->projs[i].ttl;
        wv->prev_proj_tag[i] = wv_proj_tag(&g->projs[i]);
    }
    wv->interp_transitions = g->transitions;
    wv->interp_valid = true;
}

void tod_world_view_set_interp(tod_world_view *wv, float alpha)
{
    if (wv) wv->interp_alpha = !(alpha >= 0.0f) ? 0.0f : alpha > 1.0f ? 1.0f : alpha;
}

static int64_t wv_lerp_i64(int64_t prev, int64_t cur, float alpha)
{
    /* Compare before subtracting to avoid signed overflow at extreme coordinates. */
    if ((cur > prev && (uint64_t)cur - (uint64_t)prev > 256u * 65536u) ||
        (prev > cur && (uint64_t)prev - (uint64_t)cur > 256u * 65536u)) return cur;
    return prev + (int64_t)((double)(cur - prev) * (double)alpha);
}

static int32_t wv_lerp_i32(int32_t prev, int32_t cur, float alpha)
{
    int64_t diff = (int64_t)cur - prev;
    if (diff > 256 || diff < -256) return cur;
    return prev + (int32_t)((double)diff * (double)alpha);
}

size_t tod_world_view_cache_bytes(const tod_world_view *wv)
{
    return wv ? wv->rex_bytes + wv->frame_bytes : 0;
}

static bool ci_starts(const char *s, const char *prefix)
{
    for (; *prefix; ++s, ++prefix)
        if (tod_vfs_normalize_path_byte((unsigned char)*s) !=
            tod_vfs_normalize_path_byte((unsigned char)*prefix))
            return false;
    return true;
}

static bool ci_ends(const char *s, const char *suffix)
{
    size_t n = strlen(s), m = strlen(suffix);
    return n >= m && ci_starts(s + n - m, suffix);
}

static bool wv_make_rex_room(tod_world_view *wv, size_t bytes)
{
    if (bytes > TOD_WV_REX_BUDGET_BYTES)
        return false;
    for (;;) {
        size_t open = 0;
        tod_wv_rex_slot *oldest = NULL;
        for (size_t i = 0; i < wv->rex_count; ++i) {
            tod_wv_rex_slot *slot = &wv->rexes[i];
            if (!slot->open)
                continue;
            ++open;
            if (!slot->is_fur && (!oldest || slot->last_use < oldest->last_use))
                oldest = slot;
        }
        if (open < TOD_WV_MAX_REX_OPEN &&
            bytes <= TOD_WV_REX_BUDGET_BYTES - wv->rex_bytes)
            return true;
        if (!oldest)
            return false;
        tod_world_rex_free(&oldest->rex);
        wv->rex_bytes -= oldest->bytes;
        oldest->open = false;
    }
}

static tod_world_rex *wv_open_rex(tod_world_view *wv, size_t idx)
{
    tod_wv_rex_slot *slot = &wv->rexes[idx];
    if (!slot->open) {
        tod_vfs_stat st;
        if (!tod_vfs_stat_path(wv->vfs, slot->path, &st) ||
            !wv_make_rex_room(wv, st.size) ||
            tod_world_rex_load_vfs(wv->vfs, slot->path, !slot->is_fur, &slot->rex)
                != TOD_WORLD_OK)
            return NULL;
        slot->bytes = st.size + slot->rex.entry_count * sizeof *slot->rex.entries;
        if (!wv_make_rex_room(wv, slot->bytes)) {
            tod_world_rex_free(&slot->rex);
            return NULL;
        }
        slot->open = true;
        wv->rex_bytes += slot->bytes;
    }
    slot->last_use = ++wv->use_seq;
    return &slot->rex;
}

static void wv_index_rex(tod_world_view *wv, const tod_world_lex *lex, size_t idx)
{
    tod_world_rex *rex = wv_open_rex(wv, idx);
    if (!rex)
        return;
    for (uint32_t i = 0; i < lex->res_count && i < TOD_WORLD_MAX_LEX_RES; ++i) {
        if (wv->lex_res_rex[i] != UINT16_MAX)
            continue;
        const tod_world_rex_entry *entry = tod_world_rex_find(rex, lex->resources[i].name);
        if (entry && entry->kind == lex->resources[i].kind) {
            wv->lex_res_rex[i] = (uint16_t)idx;
            wv->lex_res_entry[i] = (uint16_t)(entry - rex->entries);
            wv->bg_static_valid = false;
        }
    }
}

static void wv_sync_level(tod_world_view *wv, const tod_game *g)
{
    if (strcmp(wv->synced_level, g->level_name) == 0)
        return;
    wv_reset_level(wv);
    strcpy(wv->synced_level, g->level_name);
    const tod_world_level_info *level = tod_world_ini_find(&g->world_ini, g->level_name);
    if (!wv->vfs || !level)
        return;
    const char *root = ci_starts(level->level_dir, "World/") ? "" : "World/";
    char fur[256], quad[256];
    int nf = snprintf(fur, sizeof fur, "%s%s/%s(FUR).rex", root,
                      level->level_dir, level->fur_prefix);
    int nq = snprintf(quad, sizeof quad, "%s%s/%s(", root,
                      level->level_dir, level->lex_prefix);
    if (nf < 0 || (size_t)nf >= sizeof fur || nq < 0 || (size_t)nq >= sizeof quad)
        return;

    char mpath[256];
    if (snprintf(mpath, sizeof mpath, "%s%s/Map.map", root, level->level_dir) > 0 &&
        tod_world_map_load_vfs(wv->vfs, mpath, &wv->automap) == TOD_WORLD_OK) {
        wv->has_automap = true;
    }

    tod_vfs_stat st;
    if (tod_vfs_stat_path(wv->vfs, fur, &st)) {
        strcpy(wv->rexes[0].path, fur);
        wv->rexes[0].is_fur = true;
        wv->rex_count = 1;
        wv_index_rex(wv, &g->lex, 0);
    }
    size_t count = tod_vfs_count(wv->vfs);
    for (size_t i = 0; i < count && wv->rex_count < TOD_WV_MAX_REX; ++i) {
        if (tod_vfs_entry_at(wv->vfs, i, &st) && strlen(st.path) < sizeof quad &&
            ci_starts(st.path, quad) && ci_ends(st.path, ").rex") &&
            !(strlen(st.path) == (size_t)nf && ci_starts(st.path, fur)))
            strcpy(wv->rexes[wv->rex_count++].path, st.path);
    }
}

static const tod_world_rex_entry *wv_resource(tod_world_view *wv,
                                              const tod_world_lex *lex, uint32_t idx)
{
    if (idx >= lex->res_count || idx >= TOD_WORLD_MAX_LEX_RES)
        return NULL;
    if (wv->lex_res_rex[idx] == UINT16_MAX && wv->lex_res_entry[idx] == UINT16_MAX) {
        for (size_t i = 0; i < wv->rex_count && wv->lex_res_rex[idx] == UINT16_MAX; ++i)
            if (!wv->rexes[i].is_fur)
                wv_index_rex(wv, lex, i);
        if (wv->lex_res_rex[idx] == UINT16_MAX)
            wv->lex_res_entry[idx] = UINT16_MAX - 1; /* Scanned and absent. */
    }
    if (wv->lex_res_rex[idx] == UINT16_MAX)
        return NULL;
    tod_world_rex *rex = wv_open_rex(wv, wv->lex_res_rex[idx]);
    return rex ? &rex->entries[wv->lex_res_entry[idx]] : NULL;
}

static const tod_s8_image *wv_cached_frame(tod_world_view *wv, uint64_t key)
{
    size_t pos = wv_frame_hash_slot(key);
    while (wv->frame_hash[pos] >= 0) {
        tod_wv_frame_slot *slot = &wv->frames[wv->frame_hash[pos]];
        if (slot->used && slot->key == key) {
            slot->last_use = ++wv->use_seq;
            return &slot->img;
        }
        pos = (pos + 1u) & (TOD_WV_FRAME_HASH_CAP - 1u);
    }
    return NULL;
}

static const tod_s8_image *wv_decode_frame(tod_world_view *wv, uint64_t key,
    const tod_s8 *s8, uint16_t frame, const tod_s8_palette *pal)
{
    tod_s8_image img = {0};
    if (tod_s8_decode_frame(s8, frame, pal, false, &img) != TOD_S8_OK)
        return NULL;
    size_t img_bytes = img.rgba_size + (size_t)img.height * 2u * sizeof(uint16_t);
    if (img_bytes > TOD_WV_FRAME_BUDGET_BYTES) {
        tod_s8_image_free(&img);
        return NULL;
    }
    for (;;) {
        tod_wv_frame_slot *free_slot = NULL, *oldest = NULL;
        for (size_t i = 0; i < TOD_WV_FRAME_CACHE_SLOTS; ++i) {
            tod_wv_frame_slot *slot = &wv->frames[i];
            if (!slot->used)
                free_slot = slot;
            else if (!oldest || slot->last_use < oldest->last_use)
                oldest = slot;
        }
        if (free_slot && img_bytes <= TOD_WV_FRAME_BUDGET_BYTES - wv->frame_bytes) {
            *free_slot = (tod_wv_frame_slot){true, key, img, img_bytes, ++wv->use_seq};
            wv->frame_bytes += img_bytes;
            wv_frame_hash_rebuild(wv);
            return &free_slot->img;
        }
        wv->frame_bytes -= oldest->bytes;
        tod_s8_image_free(&oldest->img);
        oldest->used = false;
    }
}

static const tod_s8_image *wv_get_level_frame(tod_world_view *wv,
    const tod_world_lex *lex, uint32_t res_idx, uint32_t pal_idx, uint16_t frame_idx)
{
    if (res_idx >= lex->res_count || res_idx >= TOD_WORLD_MAX_LEX_RES)
        return NULL;
    if (pal_idx >= lex->res_count || pal_idx >= TOD_WORLD_MAX_LEX_RES ||
        lex->resources[pal_idx].kind != TOD_WORLD_RES_RPLT)
        pal_idx = UINT16_MAX;
    uint64_t key = (uint64_t)res_idx << 32 | (uint64_t)pal_idx << 16 | frame_idx;
    const tod_s8_image *img = wv_cached_frame(wv, key);
    if (img)
        return img;
    const tod_world_rex_entry *entry = wv_resource(wv, lex, res_idx);
    tod_s8 *s8 = NULL;
    if (!entry || tod_world_rex_open_s8(entry, &s8) != TOD_WORLD_OK)
        return NULL;
    /* The independent S8 survives REX eviction during palette resolution. */
    tod_s8_palette pal;
    entry = wv_resource(wv, lex, pal_idx);
    bool has_pal = entry && tod_world_rex_get_palette(entry, &pal) == TOD_WORLD_OK;
    img = wv_decode_frame(wv, key, s8, frame_idx, has_pal ? &pal : NULL);
    tod_s8_free(s8);
    return img;
}

#define WV_CHAR_KEY (UINT64_C(1) << 63)

static tod_wv_char_entry *wv_char(tod_world_view *wv, const char *id)
{
    tod_wv_char_entry *entry = &wv->chars[0];
    for (size_t i = 0; i < TOD_WV_MAX_CHAR_CACHE; ++i) {
        tod_wv_char_entry *slot = &wv->chars[i];
        if (slot->used && strcmp(slot->id, id) == 0)
            return slot;
        if (!slot->used || (entry->used && slot->last_use < entry->last_use))
            entry = slot;
    }
    uint64_t prefix = WV_CHAR_KEY | (uint64_t)(entry - wv->chars) << 40;
    for (size_t i = 0; i < TOD_WV_FRAME_CACHE_SLOTS; ++i) {
        tod_wv_frame_slot *slot = &wv->frames[i];
        if (slot->used && (slot->key >> 40) == (prefix >> 40)) {
            tod_s8_image_free(&slot->img);
            wv->frame_bytes -= slot->bytes;
            slot->used = false;
        }
    }
    wv_frame_hash_rebuild(wv);
    wv_free_char(entry);
    strcpy(entry->id, id);
    entry->used = true;
    char path[128];
    snprintf(path, sizeof path, "Config/Characters/%s.xml.bin", id);
    entry->loaded = tod_char_anim_load_vfs(wv->vfs, path, &entry->spec) == TOD_S8_ANIM_OK;
    entry->has_pal = entry->loaded && entry->spec.palette[0] &&
        tod_char_anim_resolve_palette_vfs(wv->vfs, entry->spec.palette, &entry->pal)
            == TOD_S8_ANIM_OK;
    return entry;
}

static bool wv_get_char_frame(tod_world_view *wv, const char *char_id,
    uint8_t armor_tier, uint8_t weapon_slot, tod_actor_anim anim, uint8_t dir,
    uint16_t anim_tick, bool use_clan_pal, const tod_s8_image **out_img)
{
    static const char *const actions[] = {"Neutral", "Run", "Attack", "Hit", "Death"};
    *out_img = NULL;
    if (!wv->vfs || !char_id || !*char_id || strlen(char_id) >= sizeof wv->chars[0].id)
        return false;
    tod_wv_char_entry *entry = wv_char(wv, char_id);
    entry->last_use = ++wv->use_seq;
    if (!entry->loaded)
        return false;

    if (use_clan_pal && entry->spec.is_samurai && armor_tier < 3) {
        if (entry->clan_pal_state[armor_tier] == 0) {
            const char *prefix = ci_starts(entry->spec.directory, "Characters/") ? "" : "Characters/";
            char cpal_path[256];
            snprintf(cpal_path, sizeof cpal_path, "%s%s/Armor%u/PAL_1/PAL_1.s8", prefix, entry->spec.directory, armor_tier);
            tod_s8 *ps8 = NULL;
            if (tod_s8_load_vfs(wv->vfs, cpal_path, &ps8) != TOD_S8_OK) {
                snprintf(cpal_path, sizeof cpal_path, "%s%s/Armor%u/PAL_1.s8", prefix, entry->spec.directory, armor_tier);
                tod_s8_load_vfs(wv->vfs, cpal_path, &ps8);
            }
            bool ok = false;
            if (ps8) {
                ok = tod_s8_palette_get(ps8, 0, &entry->clan_pals[armor_tier]);
                tod_s8_free(ps8);
            }
            entry->clan_pal_state[armor_tier] = ok ? 1 : 2;
        }
    }

    for (unsigned action = (unsigned)anim < 5 ? (unsigned)anim : 0;; action = 0) {
        const tod_char_anim_slot *slot = tod_char_anim_find_slot(&entry->spec, actions[action]);
        if (entry->clip_armor[action] != armor_tier || entry->clip_weapon[action] != weapon_slot) {
            tod_s8_free(entry->clips[action]);
            entry->clips[action] = NULL;
            entry->clip_state[action] = 0;
            entry->has_clip_pal[action] = false;
        }
        tod_s8 *s8 = entry->clips[action];
        tod_s8_palette pal;
        const tod_s8_palette *palette = entry->has_pal ? &entry->pal : NULL;
        char path[256];
        if (entry->clip_state[action] == 0) {
            entry->clip_armor[action] = armor_tier;
            entry->clip_weapon[action] = weapon_slot;
            entry->clip_state[action] = 2;
        if (slot && tod_char_anim_resolve_s8_vfs(wv->vfs, &entry->spec,
                actions[action], armor_tier, weapon_slot, path, sizeof path) == TOD_S8_ANIM_OK &&
            tod_s8_load_vfs(wv->vfs, path, &s8) == TOD_S8_OK) {
            bool has_pal = slot->palette[0] &&
                tod_char_anim_resolve_palette_vfs(wv->vfs, slot->palette, &pal) == TOD_S8_ANIM_OK;
            entry->clips[action] = s8;
            entry->clip_state[action] = 1;
            entry->clip_armor[action] = armor_tier;
            entry->clip_weapon[action] = weapon_slot;
            entry->has_clip_pal[action] = has_pal;
            if (has_pal)
                entry->clip_pals[action] = pal;
        }
        }
        if (s8) {
            if (entry->has_clip_pal[action])
                palette = &entry->clip_pals[action];
            if (use_clan_pal && entry->spec.is_samurai && armor_tier < 3 && entry->clan_pal_state[armor_tier] == 1) {
                palette = &entry->clan_pals[armor_tier];
            }
            uint8_t dirs = tod_char_anim_slot_dirs(&entry->spec, slot);
            uint16_t total = tod_s8_frame_count(s8), fpd, frame;
            if (dirs && tod_s8_anim_clip_layout(total, dirs, &fpd) == TOD_S8_ANIM_OK &&
                tod_s8_anim_frame_index(total, dirs, dir % dirs, (anim_tick / 2) % fpd,
                                        &frame) == TOD_S8_ANIM_OK) {
                uint64_t key = WV_CHAR_KEY | (uint64_t)(entry - wv->chars) << 40 |
                    (uint64_t)((armor_tier & 0x7Fu) | (use_clan_pal ? 0x80u : 0u)) << 32 |
                    (uint64_t)weapon_slot << 24 | (uint64_t)action << 16 | frame;
                *out_img = wv_cached_frame(wv, key);
                if (!*out_img)
                    *out_img = wv_decode_frame(wv, key, s8, frame, palette);
            }
        }
        if (*out_img || action == 0)
            return *out_img != NULL;
    }
}

static bool wv_orig_ui(const tod_world_view *wv, int32_t canvas_w, int32_t canvas_h)
{
    return wv && wv->ui.loaded && canvas_w >= 800 && canvas_h >= 600;
}

static void wv_orig_origin(int32_t canvas_w, int32_t canvas_h, int32_t *ox, int32_t *oy)
{
    *ox = (canvas_w - 800) / 2;
    *oy = canvas_h - 600;
}

static bool wv_hit_rect(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h)
{
    return mx >= x && mx < x + w && my >= y && my < y + h;
}

static const int32_t wv_face_x[TOD_GAME_PARTY] = {124, 180, 236, 293};

static bool wv_any_modal(const tod_world_view *wv)
{
    return wv && (wv->show_inv || wv->show_stats || wv->show_portals ||
                  wv->show_stash || wv->show_cube || wv->show_codex ||
                  wv->show_help || wv->show_options || wv->show_quests || wv->show_spells || wv->show_tactics || wv->show_service != 0);
}

static bool wv_show_quest_button(const tod_world_view *wv)
{
    return wv->ui.btn_quest_notify[0].rgba && !wv->show_help && !wv->show_stash &&
           !wv->show_cube && !wv->show_codex && !wv->show_portals && !wv->show_options;
}

static bool wv_orig_modal_ready(const tod_world_view *wv, int32_t canvas_w, int32_t canvas_h)
{
    if (!wv_orig_ui(wv, canvas_w, canvas_h) || wv->show_quests || wv->show_options || wv->show_spells || wv->show_tactics || wv->show_service != 0)
        return false;
    if (wv->show_inv || wv->show_stats) {
        return (!wv->show_inv || (wv->ui.inv_bg.rgba != NULL && wv->ui.btn_cancel_l.rgba != NULL)) &&
               (!wv->show_stats || (wv->ui.stats_bg.rgba != NULL && wv->ui.btn_cancel_r.rgba != NULL));
    }
    if (wv->show_portals)
        return wv->ui.teleport_bg.rgba != NULL && wv->ui.btn_cancel_r.rgba != NULL;
    if (wv->show_cube)
        return wv->ui.dialog_med.rgba != NULL && wv->ui.btn_cancel_r.rgba != NULL;
    return wv->ui.dialog_big.rgba != NULL && wv->ui.btn_cancel_r.rgba != NULL;
}

bool tod_world_view_orig_modal_ready(const tod_world_view *wv, int32_t canvas_w, int32_t canvas_h)
{
    return wv_orig_modal_ready(wv, canvas_w, canvas_h);
}

static uint8_t wv_portal_page(const tod_world_view *wv, const tod_game *g)
{
    size_t count = g ? g->gate_count : 0;
    size_t max_page = count > 0 ? (count - 1u) / 5u : 0u;
    if (max_page > 3u)
        max_page = 3u;
    return wv && wv->portal_page <= max_page ? wv->portal_page : (uint8_t)max_page;
}

static void wv_orig_modal_box(const tod_world_view *wv, int32_t ox, int32_t oy,
                              int32_t *bx, int32_t *by, int32_t *bw, int32_t *bh)
{
    if (wv->show_inv || wv->show_portals) {
        *bx = ox + 400;
        *by = oy;
        *bw = 400;
        *bh = 525;
    } else if (wv->show_stats) {
        *bx = ox;
        *by = oy;
        *bw = 400;
        *bh = 525;
    } else if (wv->show_cube) {
        *bx = ox + 86;
        *by = oy + 150;
        *bw = 628;
        *bh = 181;
    } else {
        *bx = ox + 86;
        *by = oy + 14;
        *bw = 628;
        *bh = 494;
    }
}

int tod_world_view_hud_hit_hero(const tod_game *g, int32_t canvas_w,
                               int32_t canvas_h, int32_t mx, int32_t my)
{
    tod_coop_hud hud;
    const tod_coop_state empty = {0};
    tod_coop_hud_layout(&hud, g ? &g->coop : &empty, canvas_w, canvas_h);
    for (int i = 0; i < TOD_GAME_PARTY; ++i) {
        const tod_coop_hud_seat *p = &hud.seat[i];
        if (mx >= p->x && mx < p->x + p->w && my >= p->y && my < p->y + p->h)
            return i;
    }
    return -1;
}

tod_wv_hud_action tod_world_view_hud_hit(const tod_world_view *wv, const tod_game *g,
                                         int32_t canvas_w, int32_t canvas_h,
                                         int32_t mx, int32_t my)
{
    if (!wv_orig_ui(wv, canvas_w, canvas_h)) {
        int h = tod_world_view_hud_hit_hero(g, canvas_w, canvas_h, mx, my);
        return h >= 0 ? (tod_wv_hud_action)(TOD_WV_HUD_HERO_0 + h) : TOD_WV_HUD_NONE;
    }
    int32_t ox, oy;
    wv_orig_origin(canvas_w, canvas_h, &ox, &oy);
    if (wv_show_quest_button(wv) &&
        wv_hit_rect(mx, my, ox + 20, oy + 402,
                    (int32_t)wv->ui.btn_quest_notify[0].width,
                    (int32_t)wv->ui.btn_quest_notify[0].height))
        return TOD_WV_HUD_TASK_QUEST;
    if (wv->show_taskbar && wv_hit_rect(mx, my, ox + 482, oy + 577, 155, 24)) {
        static const tod_wv_hud_action acts[5] = {
            TOD_WV_HUD_TASK_CHAT, TOD_WV_HUD_TASK_TACTICS, TOD_WV_HUD_TASK_SPELL,
            TOD_WV_HUD_TASK_MAP, TOD_WV_HUD_TASK_QUEST
        };
        for (int k = 0; k < 5; ++k) {
            if (wv_hit_rect(mx, my, ox + 486 + k * 22, oy + 579, 22, 22))
                return acts[k];
        }
        return TOD_WV_HUD_BG;
    }
    for (int i = 0; i < TOD_GAME_PARTY; ++i) {
        if (wv_hit_rect(mx, my, ox + wv_face_x[i], oy + 528, 49, 64))
            return (tod_wv_hud_action)(TOD_WV_HUD_HERO_0 + i);
    }
    if (wv_hit_rect(mx, my, ox + 391, oy + 557, 19, 19))
        return TOD_WV_HUD_TASKBAR;
    if (wv_hit_rect(mx, my, ox + 380, oy + 521, 41, 41))
        return TOD_WV_HUD_DAIMYO;
    if (wv_hit_rect(mx, my, ox + 358, oy + 556, 41, 41))
        return TOD_WV_HUD_STATS;
    if (wv_hit_rect(mx, my, ox + 403, oy + 556, 41, 41))
        return TOD_WV_HUD_INV;
    if (wv_hit_rect(mx, my, ox + 633, oy + 544, 37, 37))
        return TOD_WV_HUD_SWITCH_WPN;
    if (wv_hit_rect(mx, my, ox + 465, oy + 538, 36, 38))
        return TOD_WV_HUD_BELT_HP;
    if (wv_hit_rect(mx, my, ox + 503, oy + 538, 36, 38))
        return TOD_WV_HUD_BELT_KI;
    if (my >= oy + 522 || (my >= oy + 480 && (mx < ox + 122 || mx >= ox + 676)))
        return TOD_WV_HUD_BG;
    return TOD_WV_HUD_NONE;
}

typedef struct { int32_t x, y, w, h; } wv_rect;

typedef struct {
    tod_wv_modal_hit hit;
    int first_row, last_row;
    int32_t right, width;
    const char *label;
} wv_option_button;

static const wv_option_button wv_option_buttons[] = {
    {TOD_WV_MOD_CLOSE,      -1, -1,                             16,  40, "[X]"},
    {TOD_WV_MOD_OPT_DEC,     0, TOD_OPT_AUTOLOOT,                216,  44, "[<]"},
    {TOD_WV_MOD_OPT_INC,     0, TOD_OPT_AUTOLOOT,                 16,  44, "[>]"},
    {TOD_WV_MOD_OPT_SAVE,    TOD_OPT_SLOT_BASE, TOD_OPT_RESUME - 1, 100, 76, "[Save]"},
    {TOD_WV_MOD_OPT_LOAD,    TOD_OPT_SLOT_BASE, TOD_OPT_RESUME - 1,  16, 76, "[Load]"},
    {TOD_WV_MOD_OPT_RESUME,  TOD_OPT_RESUME, TOD_OPT_RESUME,     136, 112, "[Resume]"},
    {TOD_WV_MOD_OPT_QUIT,    TOD_OPT_QUIT, TOD_OPT_QUIT,         16, 112, "[Quit]"}
};

enum { WV_OPTIONS_HEIGHT = 542, WV_OPTIONS_LINES = TOD_OPT_RESUME + 3 };

static wv_rect wv_options_box(int32_t w, int32_t h)
{
    int32_t width = w - 16 < 616 ? w - 16 : 616;
    int32_t height = h - 16 < WV_OPTIONS_HEIGHT ? h - 16 : WV_OPTIONS_HEIGHT;
    return (wv_rect){(w - width) / 2, (h - height) / 2, width, height};
}

static int32_t wv_option_step(wv_rect box)
{
    return (box.h - 12) / WV_OPTIONS_LINES;
}

static int32_t wv_option_row_height(wv_rect box)
{
    int32_t step = wv_option_step(box);
    return step <= 24 ? step - 1 : 24;
}

static int32_t wv_option_row_y(wv_rect box, int row)
{
    if (box.h < WV_OPTIONS_HEIGHT) {
        int32_t step = wv_option_step(box);
        int line = row < TOD_OPT_RESUME ? row + 1 + (row >= TOD_OPT_SLOT_BASE)
                                       : WV_OPTIONS_LINES - 1;
        return box.y + (box.h - WV_OPTIONS_LINES * step) / 2 + line * step;
    }
    if (row < 0)
        return box.y + 12;
    if (row < TOD_OPT_SLOT_BASE)
        return box.y + 48 + row * 28;
    if (row < TOD_OPT_RESUME)
        return box.y + 356 + (row - TOD_OPT_SLOT_BASE) * 26;
    return box.y + 500;
}

static wv_rect wv_option_button_rect(wv_rect box, const wv_option_button *button, int row)
{
    int32_t right = box.w < 400 && button->hit == TOD_WV_MOD_OPT_DEC ? 166 : button->right;
    return (wv_rect){box.x + box.w - right - button->width,
                     wv_option_row_y(box, row), button->width, wv_option_row_height(box)};
}

static bool wv_option_button_enabled(const tod_wv_options_state *opt, tod_wv_modal_hit hit, int row)
{
    if (hit == TOD_WV_MOD_OPT_SAVE)
        return !opt->hardcore_locked;
    if (hit == TOD_WV_MOD_OPT_LOAD)
        return !opt->hardcore_locked && opt->slots[row - TOD_OPT_SLOT_BASE].occupied;
    return true;
}

static const tod_font *wv_ui_font(const tod_world_view *wv)
{
    return wv->has_ui_font && wv->ui_font.alpha ? &wv->ui_font : &wv->font;
}

static tod_wv_modal_hit wv_options_hit(const tod_world_view *wv, wv_rect box,
                                      int32_t mx, int32_t my, int *out_row)
{
    if (!wv_hit_rect(mx, my, box.x, box.y, box.w, box.h))
        return TOD_WV_MOD_BG;
    for (size_t i = 0; i < sizeof wv_option_buttons / sizeof wv_option_buttons[0]; ++i) {
        const wv_option_button *button = &wv_option_buttons[i];
        for (int row = button->first_row; row <= button->last_row; ++row) {
            wv_rect r = wv_option_button_rect(box, button, row);
            if (!wv_hit_rect(mx, my, r.x, r.y, r.w, r.h))
                continue;
            if (!wv_option_button_enabled(&wv->opt_state, button->hit, row))
                return TOD_WV_MOD_BG;
            if (out_row && row >= 0 && row < TOD_OPT_RESUME)
                *out_row = row < TOD_OPT_SLOT_BASE ? row : row - TOD_OPT_SLOT_BASE;
            return button->hit;
        }
    }
    return TOD_WV_MOD_BG;
}

static int32_t wv_fit_text(const tod_font *f, char *s, int32_t limit);

tod_wv_modal_hit tod_world_view_modal_hit(const tod_world_view *wv, const tod_game *g,
                                          int32_t canvas_w, int32_t canvas_h,
                                          int32_t mx, int32_t my, int *out_row)
{
    if (out_row)
        *out_row = -1;
    if (!wv_any_modal(wv))
        return TOD_WV_MOD_NONE;
    if (wv->show_options)
        return wv_options_hit(wv, wv_options_box(canvas_w, canvas_h), mx, my, out_row);
    if (!wv_orig_modal_ready(wv, canvas_w, canvas_h)) {
        int rows = 1, cols = 1;
        if (wv->show_quests) { cols = 2; rows = TOD_QUEST_COUNT / 2; }
        else if (wv->show_tactics) { rows = 8; }
        else if (wv->show_service) { rows = wv->show_service == 1 ? 11 : wv->show_service == 2 ? 7 : 7; }
        else if (wv->show_spells) { cols = 2; rows = TOD_SPELL_COUNT / 2; }
        else if (wv->show_inv) { cols = 2; rows = TOD_GAME_INV_MAX / 2; }
        else if (wv->show_stats) { rows = 11; }
        else if (wv->show_portals) { rows = g ? (int)g->gate_count : 0; }
        else if (wv->show_stash) { cols = 2; rows = TOD_ENDGAME_STASH_MAX / 2; }
        else if (wv->show_cube) { rows = 4; }
        else if (wv->show_codex) { cols = 2; rows = TOD_ENDGAME_CODEX_MAX / 2; }
        else { rows = 11; }
        tod_coop_hud hud;
        const tod_coop_state empty = {0};
        tod_coop_hud_layout(&hud, g ? &g->coop : &empty, canvas_w, canvas_h);
        int32_t gh = wv_orig_ui(wv, canvas_w, canvas_h)
                         ? (canvas_h > 120 ? canvas_h - 120 : canvas_h)
                         : (hud.gameplay_h > 0 ? hud.gameplay_h : canvas_h);
        int32_t step = wv->font.glyph_h + 3, w = canvas_w < 580 ? canvas_w : 580;
        if (wv->show_quests && gh >= 148 + rows + 3 && step > (gh - 148) / (rows + 3))
            step = (gh - 148) / (rows + 3);
        int32_t h = ((2 + (wv->show_quests ? 1 : 0) + (wv->show_inv ? 1 : 0)) * step + rows * step) + 8, left = (canvas_w - w) / 2;
        int32_t top = h < gh ? (gh - h) / 2 : 0;
        if (!wv_hit_rect(mx, my, left, top, w, h))
            return TOD_WV_MOD_NONE;
        int32_t ry = my - (top + 2 * step + 4);
        if (ry >= 0) {
            int row = ry / step;
            if (row >= 0 && row < rows) {
                int col = cols == 2 && (mx - left) >= w / 2 ? 1 : 0;
                if (wv->show_stats && !wv->show_inv) {
                    int owner = wv->inv_target_hero;
                    if (g && owner >= 0 && owner < TOD_GAME_PARTY &&
                        g->party[owner].stat_points > 0 && row >= 2 && row <= 6) {
                        const tod_game_hero *hero = &g->party[owner];
                        const char *names[] = {"STR", "DEX", "VIT", "CHA", "KI"};
                        int32_t values[] = {hero->str, hero->dex, hero->vit, hero->charisma, hero->max_ki};
                        char line[160];
                        snprintf(line, sizeof line, "%s: %" PRId32 " [+]", names[row - 2], values[row - 2]);
                        wv_fit_text(&wv->font, line, row < 7 ? w / 2 - 16 : w - 16);
                        char *button = strstr(line, "[+]");
                        if (button) {
                            *button = '\0';
                            int32_t x = left + 8 + tod_font_measure_text(&wv->font, line, 1);
                            int32_t width = tod_font_measure_text(&wv->font, "[+]", 1);
                            if (mx >= x && mx - x < width) {
                                if (out_row) *out_row = row - 1;
                                return TOD_WV_MOD_OPT_INC;
                            }
                        }
                    }
                    return TOD_WV_MOD_BG;
                }
                if (out_row)
                    *out_row = col * rows + row;
                if (wv->show_spells && (mx - left) % (w / 2) >= w / 2 - 30)
                    return TOD_WV_MOD_OPT_INC;
                return TOD_WV_MOD_ROW;
            }
        }
        return TOD_WV_MOD_BG;
    }

    int32_t ox, oy, bx, by, bw, bh;
    wv_orig_origin(canvas_w, canvas_h, &ox, &oy);

    if (wv->show_inv || wv->show_stats) {
        if (wv->show_inv && wv_hit_rect(mx, my, ox + 400, oy, 400, 525)) {
            bx = ox + 400; by = oy;
            if (wv_hit_rect(mx, my, bx + 20, by + 107, 30, 32)) return TOD_WV_MOD_PREV_HERO;
            if (wv_hit_rect(mx, my, bx + 52, by + 107, 30, 32)) return TOD_WV_MOD_NEXT_HERO;
            if (wv_hit_rect(mx, my, bx + 28, by + 163, 45, 32)) return TOD_WV_MOD_OPEN_CUBE;
            if (wv_hit_rect(mx, my, bx + 28, by + 220, 45, 32)) return TOD_WV_MOD_OPEN_STASH;
            if (wv_hit_rect(mx, my, bx + 28, by + 276, 45, 32)) return TOD_WV_MOD_CLOSE;
            int32_t gx = bx + 20, gy = by + 322, gw = 350, gh = 172;
            if (wv_hit_rect(mx, my, gx, gy, gw, gh)) {
                int col = (mx - gx) / 35;
                int row = (my - gy) / 43;
                int idx = row * 10 + col;
                if ((idx >= 0 && idx < TOD_GAME_INV_MAX) ||
                    (idx == 30 && g && g->health_potions > 0) ||
                    (idx == 31 && g && g->ki_potions > 0)) {
                    if (out_row) *out_row = idx;
                    return TOD_WV_MOD_ROW;
                }
            }
            return TOD_WV_MOD_BG;
        }
        if (wv->show_stats && wv_hit_rect(mx, my, ox, oy, 400, 525)) {
            bx = ox; by = oy;
            if (wv->ui.btn_quest_notify[0].rgba &&
                wv_hit_rect(mx, my, ox + 20, oy + 402,
                            (int32_t)wv->ui.btn_quest_notify[0].width,
                            (int32_t)wv->ui.btn_quest_notify[0].height))
                return TOD_WV_MOD_NONE;
            if (wv_hit_rect(mx, my, bx + 23, by + 85, 30, 32)) return TOD_WV_MOD_PREV_HERO;
            if (wv_hit_rect(mx, my, bx + 55, by + 85, 30, 32)) return TOD_WV_MOD_NEXT_HERO;
            if (wv_hit_rect(mx, my, bx + 318, by + 384, 45, 32)) return TOD_WV_MOD_CLOSE;
            if (g) {
                int owner = (wv->inv_target_hero >= 0 && wv->inv_target_hero < TOD_GAME_PARTY)
                            ? wv->inv_target_hero : (int)g->active_hero;
                if (owner < 0 || owner >= TOD_GAME_PARTY) owner = 0;
                if (g->party[owner].stat_points > 0) {
                    const tod_font *sf = wv_ui_font(wv);
                    static const int ys[] = {140, 197, 254, 303};
                    static const int rows[] = {1, 2, 3, 5};
                    int32_t width = tod_font_measure_text(sf, "[+]", 1);
                    for (size_t i = 0; i < sizeof ys / sizeof ys[0]; ++i) {
                        if (wv_hit_rect(mx, my, bx + 142, by + ys[i], width, sf->glyph_h)) {
                            if (out_row) *out_row = rows[i];
                            return TOD_WV_MOD_OPT_INC;
                        }
                    }
                    char prefix[64];
                    snprintf(prefix, sizeof prefix, "CHA: %" PRId32 " ", g->party[owner].charisma);
                    int32_t x = bx + 100 + tod_font_measure_text(sf, prefix, 1);
                    if (wv_hit_rect(mx, my, x, by + 330, width, sf->glyph_h)) {
                        if (out_row) *out_row = 4;
                        return TOD_WV_MOD_OPT_INC;
                    }
                }
            }
            return TOD_WV_MOD_BG;
        }
        return TOD_WV_MOD_NONE;
    }

    wv_orig_modal_box(wv, ox, oy, &bx, &by, &bw, &bh);
    if (!wv_hit_rect(mx, my, bx, by, bw, bh))
        return TOD_WV_MOD_NONE;
    if (wv->show_portals) {
        if (wv_hit_rect(mx, my, bx + 302, by + 454, 45, 32)) return TOD_WV_MOD_CLOSE;
        for (int t = 0; t < 4; ++t) {
            if (wv_hit_rect(mx, my, bx + 13 + t * 62, by + 443, 58, 42) &&
                (size_t)t * 5u < (g ? g->gate_count : 0u)) {
                if (out_row)
                    *out_row = t;
                return TOD_WV_MOD_PORTAL_TAB;
            }
        }
        uint8_t page = wv_portal_page(wv, g);
        size_t base = (size_t)page * 5u;
        size_t count = g ? g->gate_count : 0u;
        for (size_t slot = 0; slot < 5 && base + slot < count; ++slot) {
            if (wv_hit_rect(mx, my, bx + 7, by + 21 + (int32_t)slot * 83, 380, 78)) {
                if (out_row)
                    *out_row = (int)(base + slot);
                return TOD_WV_MOD_ROW;
            }
        }
        return TOD_WV_MOD_BG;
    }
    if (wv->show_cube) {
        if (wv_hit_rect(mx, my, bx + 548, by + 132, 45, 32)) return TOD_WV_MOD_CLOSE;
        const int32_t gx = bx + 32, gy = by + 56, gw = 564, step = 18;
        if (wv_hit_rect(mx, my, gx, gy, gw, 4 * step)) {
            if (out_row)
                *out_row = (my - gy) / step;
            return TOD_WV_MOD_ROW;
        }
        return TOD_WV_MOD_BG;
    }
    if (wv_hit_rect(mx, my, bx + 548, by + 438, 45, 32))
        return TOD_WV_MOD_CLOSE;
    if (wv->show_stash) {
        const int rows = TOD_ENDGAME_STASH_MAX / 2;
        const int32_t gx = bx + 32, gy = by + 76, gw = 564, step = 18;
        if (wv_hit_rect(mx, my, gx, gy, gw, rows * step)) {
            int col = (mx - gx) >= gw / 2 ? 1 : 0;
            int row = (my - gy) / step;
            if (out_row)
                *out_row = col * rows + row;
            return TOD_WV_MOD_ROW;
        }
    }
    return TOD_WV_MOD_BG;
}

typedef struct {
    int32_t sort_y, tie, screen_x, screen_y;
    int32_t world_x, world_y, sort_group;
    int32_t bl, bt, br, bb;
    uint8_t kind;
    uint32_t idx;
    uint16_t frame;
} wv_draw_item;

static int wv_draw_order(const void *lhs, const void *rhs)
{
    const wv_draw_item *a = lhs, *b = rhs;
    if (a->sort_y != b->sort_y)
        return a->sort_y < b->sort_y ? -1 : 1;
    return (a->tie > b->tie) - (a->tie < b->tie);
}

typedef struct { int64_t min_x, max_x, min_y, max_y; } wv_sprite_bounds;

static void wv_topo_sort(tod_world_view *wv, const tod_world_lex *lex, wv_draw_item *queue, size_t count)
{
    if (!lex || !queue || count <= 1 || count > 1024)
        return;
    size_t words = (count + 63u) / 64u;
    if (count > wv->topo_capacity) {
        size_t capacity = count;
        size_t capacity_words = (capacity + 63u) / 64u;
        uint64_t *adj = malloc(capacity * capacity_words * sizeof *adj);
        uint16_t *indeg = malloc(capacity * sizeof *indeg);
        uint16_t *order = malloc(capacity * sizeof *order);
        uint8_t *done = malloc(capacity);
        wv_draw_item *out = malloc(capacity * sizeof *out);
        if (!adj || !indeg || !order || !done || !out) {
            free(adj); free(indeg); free(order); free(done); free(out);
            return;
        }
        free(wv->topo_adj); free(wv->topo_indeg);
        free(wv->topo_order);
        free(wv->topo_done); free(wv->topo_out);
        wv->topo_adj = adj; wv->topo_indeg = indeg;
        wv->topo_order = order;
        wv->topo_done = done; wv->topo_out = out;
        wv->topo_capacity = capacity;
    }
    uint64_t *adj = wv->topo_adj;
    uint16_t *indeg = wv->topo_indeg;
    uint8_t *done = wv->topo_done;
    wv_draw_item *out = wv->topo_out;
    memset(adj, 0, count * words * sizeof *adj);
    memset(indeg, 0, count * sizeof *indeg);
    memset(done, 0, count);

    uint16_t *order = wv->topo_order;
    for (size_t i = 0; i < count; ++i) {
        size_t j = i;
        while (j > 0 && queue[order[j - 1]].bt > queue[i].bt) {
            order[j] = order[j - 1];
            --j;
        }
        order[j] = (uint16_t)i;
    }
    for (size_t i = 0; i < count; ++i) {
        size_t first = order[i];
        for (size_t j = i + 1; j < count; ++j) {
            size_t second = order[j];
            if (queue[second].bt >= queue[first].bb)
                break;
            size_t a = first < second ? first : second;
            size_t b = first < second ? second : first;
            const wv_draw_item *qa = &queue[a];
            const wv_draw_item *qb = &queue[b];
            if (!(qa->bl < qb->br && qb->bl < qa->br && qa->bt < qb->bb && qb->bt < qa->bb))
                continue;
            int dir = 0;
            if (qa->kind != 0 && qb->kind != 0) {
                dir = (qa->world_y <= qb->world_y) ? -1 : 1;
            } else if (qa->kind == 0 && qb->kind != 0) {
                int32_t wy = tod_world_lex_eval_sort_y(lex, qa->sort_group, qb->world_x, qa->sort_y);
                dir = (qb->world_y < wy) ? 1 : -1;
            } else if (qa->kind != 0 && qb->kind == 0) {
                int32_t wy = tod_world_lex_eval_sort_y(lex, qb->sort_group, qa->world_x, qb->sort_y);
                dir = (qa->world_y < wy) ? -1 : 1;
            } else if (qa->sort_group >= 0 && qb->sort_group >= 0 &&
                       lex->sort_groups && lex->sort_verts &&
                       (size_t)qa->sort_group < lex->sort_group_count &&
                       (size_t)qb->sort_group < lex->sort_group_count) {
                if (qa->sort_group == qb->sort_group) {
                    dir = (qa->idx < qb->idx) ? -1 : 1;
                } else {
                    const tod_world_lex_sort_group *ga = &lex->sort_groups[qa->sort_group];
                    const tod_world_lex_sort_group *gb = &lex->sort_groups[qb->sort_group];
                    if (ga->vert_count > 0 && gb->vert_count > 0 &&
                        (size_t)ga->vert_offset + ga->vert_count <= lex->sort_vert_count &&
                        (size_t)gb->vert_offset + gb->vert_count <= lex->sort_vert_count) {
                        const tod_world_lex_vertex *va = &lex->sort_verts[ga->vert_offset];
                        const tod_world_lex_vertex *vb = &lex->sort_verts[gb->vert_offset];
                        int32_t ax0 = va[0].x, ax1 = va[ga->vert_count - 1u].x;
                        int32_t bx0 = vb[0].x, bx1 = vb[gb->vert_count - 1u].x;
                        int32_t ox0 = ax0 > bx0 ? ax0 : bx0;
                        int32_t ox1 = ax1 < bx1 ? ax1 : bx1;
                        if (ox0 <= ox1) {
                            int32_t oxm = ox0 + (ox1 - ox0) / 2;
                            int32_t ya0 = tod_world_lex_eval_sort_y(lex, qa->sort_group, ox0, qa->sort_y);
                            int32_t yb0 = tod_world_lex_eval_sort_y(lex, qb->sort_group, ox0, qb->sort_y);
                            int32_t yam = tod_world_lex_eval_sort_y(lex, qa->sort_group, oxm, qa->sort_y);
                            int32_t ybm = tod_world_lex_eval_sort_y(lex, qb->sort_group, oxm, qb->sort_y);
                            int32_t ya1 = tod_world_lex_eval_sort_y(lex, qa->sort_group, ox1, qa->sort_y);
                            int32_t yb1 = tod_world_lex_eval_sort_y(lex, qb->sort_group, ox1, qb->sort_y);
                            int64_t diff = (int64_t)(yb0 - ya0) + (int64_t)(ybm - yam) + (int64_t)(yb1 - ya1);
                            if (diff > 0)
                                dir = -1;
                            else if (diff < 0)
                                dir = 1;
                        } else {
                            int32_t a_min = INT32_MAX, a_max = INT32_MIN;
                            int32_t b_min = INT32_MAX, b_max = INT32_MIN;
                            for (uint16_t k = 0; k < ga->vert_count; ++k) {
                                if (va[k].y < a_min) a_min = va[k].y;
                                if (va[k].y > a_max) a_max = va[k].y;
                            }
                            for (uint16_t k = 0; k < gb->vert_count; ++k) {
                                if (vb[k].y < b_min) b_min = vb[k].y;
                                if (vb[k].y > b_max) b_max = vb[k].y;
                            }
                            if (a_max < b_min)
                                dir = -1;
                            else if (b_max < a_min)
                                dir = 1;
                        }
                    }
                }
            } else if (qa->sort_group >= 0) {
                int32_t wy = tod_world_lex_eval_sort_y(lex, qa->sort_group, qb->world_x, qa->sort_y);
                dir = (qb->sort_y < wy) ? 1 : (qb->sort_y > wy ? -1 : 0);
            } else if (qb->sort_group >= 0) {
                int32_t wy = tod_world_lex_eval_sort_y(lex, qb->sort_group, qa->world_x, qb->sort_y);
                dir = (qa->sort_y < wy) ? -1 : (qa->sort_y > wy ? 1 : 0);
            } else {
                dir = (qa->sort_y < qb->sort_y) ? -1 : (qa->sort_y > qb->sort_y ? 1 : 0);
            }
            if (dir < 0) {
                adj[a * words + (b >> 6)] |= 1ull << (b & 63u);
                indeg[b]++;
            } else if (dir > 0) {
                adj[b * words + (a >> 6)] |= 1ull << (a & 63u);
                indeg[a]++;
            }
        }
    }

    for (size_t k = 0; k < count; ++k) {
        size_t best = count;
        uint16_t best_deg = UINT16_MAX;
        for (size_t u = 0; u < count; ++u) {
            if (done[u])
                continue;
            if (indeg[u] == 0) {
                best = u;
                break;
            }
            if (indeg[u] < best_deg) {
                best_deg = indeg[u];
                best = u;
            }
        }
        if (best >= count)
            break;
        done[best] = 1;
        out[k] = queue[best];
        const uint64_t *row = &adj[best * words];
        for (size_t w = 0; w < words; ++w) {
            uint64_t bits = row[w];
            while (bits) {
                unsigned bit;
#if defined(__GNUC__) || defined(__clang__)
                bit = (unsigned)__builtin_ctzll(bits);
#else
                bit = 0;
                uint64_t tmp = bits;
                while ((tmp & 1ull) == 0ull) { tmp >>= 1; ++bit; }
#endif
                size_t v = (w << 6) + bit;
                if (v < count && indeg[v] > 0)
                    indeg[v]--;
                bits &= bits - 1ull;
            }
        }
    }
    memcpy(queue, out, count * sizeof *out);
}

static void wv_text_rgba(tod_canvas *c, const tod_font *f, int32_t x, int32_t y,
                         const char *s, uint8_t r, uint8_t g, uint8_t b)
{
    tod_font_draw_text(c, f, x, y, s, r, g, b, 255, 1, true);
}

static void wv_text(tod_canvas *c, const tod_font *f, int32_t x, int32_t y, const char *s)
{
    wv_text_rgba(c, f, x, y, s, 240, 240, 240);
}

static void wv_rarity_rgb(tod_item_rarity r, uint8_t rgb[3])
{
    static const uint8_t colors[][3] = {
        [TOD_RARITY_NORMAL] = {230, 230, 230},
        [TOD_RARITY_MAGIC] = {102, 163, 255},
        [TOD_RARITY_RARE] = {255, 224, 90},
        [TOD_RARITY_UNIQUE] = {218, 165, 80},
        [TOD_RARITY_WAYSTONE] = {184, 120, 255},
        [TOD_RARITY_UBER_FRAGMENT] = {235, 76, 92},
        [TOD_RARITY_COMPONENT] = {64, 218, 186}
    };
    if ((unsigned)r >= sizeof colors / sizeof colors[0])
        r = TOD_RARITY_NORMAL;
    memcpy(rgb, colors[r], sizeof colors[0]);
}

static void wv_coop_rgb(size_t seat, uint8_t rgb[3])
{
    static const uint8_t colors[TOD_GAME_PARTY][3] = {
        {235, 193, 91}, {80, 210, 240}, {92, 224, 132}, {240, 115, 175}
    };
    memcpy(rgb, colors[seat < TOD_GAME_PARTY ? seat : 0], sizeof colors[0]);
}

static void wv_diamond(tod_canvas *c, int32_t x, int32_t y, int32_t radius,
                       uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    for (int32_t d = -radius; d <= radius; ++d) {
        int32_t half = radius - abs(d);
        tod_canvas_fill_rect(c, x - half, y + d, 2 * half + 1, 1, r, g, b, a);
    }
}

static void wv_ground_ring(tod_canvas *c, int32_t x, int32_t y, int32_t radius,
                           const uint8_t rgb[3], uint8_t alpha)
{
    static const uint8_t span[] = {16, 15, 14, 11, 6};
    for (int32_t dy = -4; dy <= 4; ++dy) {
        int32_t half = radius * span[abs(dy)] / 16;
        if (abs(dy) == 4) {
            tod_canvas_fill_rect(c, x - half, y + dy, 2 * half + 1, 1,
                                 rgb[0], rgb[1], rgb[2], alpha);
        } else {
            int32_t next = radius * span[abs(dy) + 1] / 16;
            int32_t width = half - next + 1;
            tod_canvas_fill_rect(c, x - half, y + dy, width, 1, rgb[0], rgb[1], rgb[2], alpha);
            tod_canvas_fill_rect(c, x + next, y + dy, width, 1, rgb[0], rgb[1], rgb[2], alpha);
        }
    }
}

static bool wv_near(const tod_game_hero *hero, int32_t x, int32_t y, int32_t radius)
{
    if (!hero)
        return false;
    int64_t dx = hero->x / 65536 - x, dy = hero->y / 65536 - y;
    return dx >= -radius && dx <= radius && dy >= -radius && dy <= radius &&
           dx * dx + dy * dy <= (int64_t)radius * radius;
}

static int32_t wv_fit_text(const tod_font *f, char *s, int32_t limit)
{
    int32_t width = tod_font_measure_text(f, s, 1);
    if (width <= limit)
        return width;
    size_t len = strlen(s);
    int32_t dots = 3 * f->advance[(unsigned char)'.'];
    if (len >= 3 && dots <= limit) {
        do {
            width -= f->advance[(unsigned char)s[--len]];
        } while (len && (width + dots > limit || s[len - 1] == ' '));
        if (strlen(s) - len >= 3) {
            memcpy(s + len, "...", 4);
            return width + dots;
        }
    }
    while (len && width > limit)
        width -= f->advance[(unsigned char)s[--len]];
    s[len] = '\0';
    return width;
}

static void wv_pill(tod_canvas *c, const tod_font *f, int32_t x, int32_t y,
                    char *label, const uint8_t rgb[3])
{
    if (c->w < 10 || y <= -(int32_t)f->glyph_h - 5 || y >= c->h || x < -20 || x >= c->w + 20)
        return;
    int32_t w = wv_fit_text(f, label, c->w - 10) + 10;
    int32_t left = x - w / 2, h = f->glyph_h + 5;
    if (left < 0)
        left = 0;
    if (left > c->w - w)
        left = c->w - w;
    tod_canvas_fill_rect(c, left, y, w, h, 14, 16, 23, 235);
    tod_canvas_frame_rect(c, left, y, w, h, rgb[0], rgb[1], rgb[2], 195);
    wv_text_rgba(c, f, left + 5, y + 2, label, rgb[0], rgb[1], rgb[2]);
}

static bool wv_contains_case(const char *s, const char *needle)
{
    for (; *s; ++s) {
        const char *a = s, *b = needle;
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { ++a; ++b; }
        if (!*b) return true;
    }
    return false;
}

static const char *wv_stance_name(const tod_game *g)
{
    static const char *const names[] = {"AGG", "NEU", "DEF", "HLD"};
    return (unsigned)g->ai.stance < TOD_STANCE_COUNT ? names[g->ai.stance] : "NEU";
}

static void wv_use_label(tod_canvas *c, const tod_font *f, int32_t x, int32_t y,
                         const char *name, const uint8_t rgb[3])
{
    char label[56];
    snprintf(label, sizeof label, "[U] %s", name);
    wv_pill(c, f, x, y, label, rgb);
}

static void wv_entrance(tod_canvas *c, const tod_font *f, const tod_game *g,
                        const tod_game_hero *hero, const tod_endgame_entrance *e,
                        int32_t x, int32_t y)
{
    static const uint8_t colors[][3] = {
        [TOD_ENTRANCE_CAVE] = {230, 76, 99},
        [TOD_ENTRANCE_PORTAL] = {178, 117, 255},
        [TOD_ENTRANCE_HOUSE] = {229, 173, 94},
        [TOD_ENTRANCE_SHRINE] = {255, 203, 115},
        [TOD_ENTRANCE_DEEP_STAIRS] = {115, 164, 248},
        [TOD_ENTRANCE_RETURN] = {82, 226, 238},
        [TOD_ENTRANCE_UBER] = {242, 98, 65}
    };
    const uint8_t *rgb = colors[e->kind];
    bool rift = e->kind == TOD_ENTRANCE_PORTAL || e->kind == TOD_ENTRANCE_RETURN ||
                e->kind == TOD_ENTRANCE_DEEP_STAIRS;
    wv_ground_ring(c, x, y, 21, rgb, 80);
    wv_ground_ring(c, x, y, 16, rgb, 180);
    for (int32_t row = 0; row < 27; ++row) {
        int32_t half = row < 8 ? 5 + row : 13;
        int32_t cy = y - 28 + row;
        tod_canvas_fill_rect(c, x - half - 2, cy, 2 * half + 5, 1, rgb[0], rgb[1], rgb[2], 72);
        tod_canvas_fill_rect(c, x - half, cy, 2 * half + 1, 1, rgb[0], rgb[1], rgb[2], 224);
        if (row >= 3)
            tod_canvas_fill_rect(c, x - half + 3, cy, 2 * half - 5, 1, 22, 16, 30, 255);
    }
    int32_t pulse = (int32_t)((g->tick / 4u) % 8u);
    if (pulse > 4)
        pulse = 8 - pulse;
    wv_diamond(c, x, y - 13, 5 + pulse, rgb[0], rgb[1], rgb[2], 110);
    wv_diamond(c, x, y - 13, 3, rift ? 122 : 255, rift ? 242 : 204, rift ? 255 : 125, 245);
    tod_canvas_fill_rect(c, x - 12, y - 2, 25, 2, rgb[0], rgb[1], rgb[2], 208);
    if (g->in_procedural_dungeon || e->target_depth > 0 || wv_near(hero, e->x, e->y, 160))
        wv_use_label(c, f, x, y - 34 - f->glyph_h, e->label, rgb);
}

static void wv_prop(tod_canvas *c, const tod_font *f, const tod_game_hero *hero,
                    const tod_endgame_prop *p, int32_t x, int32_t y)
{
    static const uint8_t colors[][3] = {
        [TOD_PROP_CHEST] = {228, 180, 77},
        [TOD_PROP_HEAL_SHRINE] = {66, 227, 151},
        [TOD_PROP_FRENZY_SHRINE] = {255, 162, 77},
        [TOD_PROP_CUBE_ALTAR] = {94, 222, 243}
    };
    const uint8_t dim[] = {129, 128, 132};
    const uint8_t *rgb = p->used ? dim : colors[p->kind];
    int32_t top;
    if (p->kind == TOD_PROP_CHEST) {
        top = y - 13;
        tod_canvas_fill_rect(c, x - 10, top, 20, 6, 117, 70, 42, p->used ? 150 : 255);
        tod_canvas_fill_rect(c, x - 12, top + 5, 24, 9, 67, 45, 37, 255);
        tod_canvas_frame_rect(c, x - 12, top + 5, 24, 9, rgb[0], rgb[1], rgb[2], 255);
        tod_canvas_fill_rect(c, x - 2, top + 4, 4, 5, rgb[0], rgb[1], rgb[2], 255);
    } else {
        bool altar = p->kind == TOD_PROP_CUBE_ALTAR;
        top = y - (altar ? 17 : 24);
        wv_ground_ring(c, x, y, 13, rgb, 148);
        tod_canvas_fill_rect(c, x - 10, y - 4, 20, 4, 60, 68, 80, 255);
        tod_canvas_fill_rect(c, x - 5, top + 5, 10, y - top - 8, 52, 60, 70, 255);
        wv_diamond(c, x, top + 5, 7, rgb[0], rgb[1], rgb[2], 108);
        if (altar)
            tod_canvas_frame_rect(c, x - 3, top + 2, 7, 7, rgb[0], rgb[1], rgb[2], 255);
        else
            wv_diamond(c, x, top + 5, 4, rgb[0], rgb[1], rgb[2], 255);
    }
    if (wv_near(hero, p->x, p->y, 140))
        wv_use_label(c, f, x, top - f->glyph_h - 6, p->label, rgb);
}

static void wv_meter(tod_canvas *c, int32_t x, int32_t y, int32_t w, int32_t h,
                     int32_t value, int32_t max, uint8_t r, uint8_t g, uint8_t b)
{
    tod_canvas_fill_rect(c, x, y, w, h, 14, 16, 22, 255);
    if (w > 0 && value > 0 && max > 0)
        tod_canvas_fill_rect(c, x, y, (int32_t)((int64_t)w * (value < max ? value : max) / max),
                             h, r, g, b, 255);
}

static bool wv_inv_delta(const tod_game *g, int owner, int idx, char *line, size_t size, uint8_t rgb[3])
{
    if (idx < 0 || idx >= TOD_GAME_INV_MAX) return false;
    const tod_game_item *item = &g->inv[idx], *equipped = NULL;
    bool weapon = item->kind == TOD_LOOT_SWORD || item->kind == TOD_LOOT_BOW;
    if (!item->occupied || (!weapon && item->kind != TOD_LOOT_ARMOR) ||
        item->equip_slot >= TOD_EQUIP_SLOT_COUNT) return false;
    for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i)
        if (g->inv[i].occupied && g->inv[i].equipped_by == owner &&
            g->inv[i].equip_slot == item->equip_slot) { equipped = &g->inv[i]; break; }
    int64_t delta = (int64_t)(weapon ? item->bonus_dmg : item->bonus_arm) -
                    (equipped ? (weapon ? equipped->bonus_dmg : equipped->bonus_arm) : 0);
    snprintf(line, size, "vs Equipped: %+" PRId64 " %s%s", delta,
             weapon ? "Dmg" : "Arm", equipped ? "" : " (empty slot)");
    rgb[0] = delta > 0 ? 110 : delta < 0 ? 240 : 198;
    rgb[1] = delta > 0 ? 235 : delta < 0 ? 105 : 192;
    rgb[2] = delta > 0 ? 120 : delta < 0 ? 95 : 174;
    return true;
}

static void wv_modal(const tod_world_view *wv, tod_canvas *c, const tod_game *g)
{
    static const char *const help[] = {
        "Mouse Move/Attack | WASD/Arrows Move", "1-4 Hero | Space Attack",
        "H Health | J Ki | 5 Antidote | 6 Restorative", "G Pickup | U Stairs/Talk",
        "I Inventory | P Portals | F1 Help", "F5 Save | F9 Load | T Tactics | F Cycle Formation",
        "B Blacksmith | N Priest | Y Daimyo Roster",
        "[Alt/L] Loot Filter | [V] Vault | [C] Cube | Q Quest Log | X Codex | [R] Reset World",
        "O / Esc: Options & Save Slots",
        "F11 / Shift+F11 / F12: Fullscreen / Display / Shot",
        "Gamepad: Stick Move, A Attack, B Use, Start Menu"
    };
    static const char *const recipes[] = {
        "[1] 3 Components -> Radiant Core", "[2] Gear + Component -> Reforge",
        "[3] 3 Waystones -> Abyssal Waystone", "[4] 3 Uber Frags -> Open Uber Portal"
    };
    enum { INV, STATS, PORTALS, STASH, CUBE, CODEX, SPELLS, SERVICE, TACTICS, QUESTS, HELP } mode =
        wv->show_quests ? QUESTS : wv->show_tactics ? TACTICS : wv->show_service ? SERVICE : wv->show_spells ? SPELLS : wv->show_inv ? INV : wv->show_stats ? STATS :
        wv->show_portals ? PORTALS : wv->show_stash ? STASH :
        wv->show_cube ? CUBE : wv->show_codex ? CODEX : HELP;
    int owner = wv->show_spells ? (int)g->active_hero :
                ((wv->inv_target_hero >= 0 && wv->inv_target_hero < TOD_GAME_PARTY)
                 ? wv->inv_target_hero : 0);
    const tod_game_hero *hero = &g->party[owner];
    const tod_font *f = &wv->font;
    uint32_t discovered = g->profile ? g->profile->codex_discovered : 0;
    char title[80], hint[96] = "";
    size_t cols = 1, rows;
    switch (mode) {
    case QUESTS: {
        unsigned completed = 0;
        for (size_t i = 0; i < TOD_QUEST_COUNT; ++i)
            completed += g->quests.status[i] == TOD_QSTAT_DONE;
        snprintf(title, sizeof title, "STRATEGIC QUEST LOG (Completed: %u/12)%s", completed,
                 g->quests.campaign_victory ? " [VICTORY / NG+ UNLOCKED]" : "");
        snprintf(hint, sizeof hint, "Non-sequential campaign quests  [Q] Close  [X] Holy Grail Codex");
        cols = 2; rows = TOD_QUEST_COUNT / 2;
        break;
    }
    case TACTICS:
        snprintf(title, sizeof title, "CLAN TACTICS & FORMATIONS");
        snprintf(hint, sizeof hint, "Click/Enter: Apply  [T] Tactics  [F] Cycle Formation  Esc: Close");
        rows = 8;
        break;
    case SERVICE:
        snprintf(title, sizeof title, "%s (Gold: %" PRId32 ")", wv->show_service == 1 ? "DAIMYO SHRINE ROSTER" : wv->show_service == 2 ? "BLACKSMITH FORGE" : "SHRINE PRIEST", g->gold);
        snprintf(hint, sizeof hint, "%s", wv->show_service == 1 ? "Click/Enter: Swap Reserve or Revive  [P] Portals  Esc: Close" : "Click/Enter: Select Service  Esc: Close");
        rows = wv->show_service == 1 ? 11 : wv->show_service == 2 ? 7 : 7;
        break;
    case SPELLS:
        snprintf(title, sizeof title, "SPELLBOOK - %.32s (Pts: %u, Ki: %" PRId32 "/%" PRId32 ")", hero->display_name, hero->spell_points, hero->ki, hero->max_ki);
        snprintf(hint, sizeof hint, "Click/Enter: Select  U/+: Upgrade  Right-Click/E: Cast  Esc: Close");
        cols = 2; rows = TOD_SPELL_COUNT / 2; break;
    case INV: {
        snprintf(title, sizeof title, "Inventory [I] -> H%d %.32s",
                 owner + 1, g->party[owner].display_name);
        snprintf(hint, sizeof hint, "RMB: Equip/Use | Shift+Click: Stash/Sell | Enter: Use");
        cols = 2;
        rows = TOD_GAME_INV_MAX / cols;
        break;
    }
    case STATS:
        snprintf(title, sizeof title, "Hero Stats -> H%d %.32s", owner + 1, hero->display_name);
        snprintf(hint, sizeof hint, "Left/Right: Hero  1-5/[+]: Spend Pts  Esc: Close");
        rows = 11;
        break;
    case PORTALS:
        snprintf(title, sizeof title, "Portals [P]");
        snprintf(hint, sizeof hint, "Click a destination or press [1..4] to travel");
        rows = g->gate_count;
        break;
    case STASH:
        snprintf(title, sizeof title, "Shared Vault [V]");
        snprintf(hint, sizeof hint, "Arrows/Click + Enter/U or [1..4] to withdraw | [I] Inv");
        cols = 2;
        rows = TOD_ENDGAME_STASH_MAX / cols;
        break;
    case CUBE:
        snprintf(title, sizeof title, "Horadric Cube [C]");
        rows = sizeof recipes / sizeof recipes[0];
        break;
    case CODEX: {
        size_t count = 0;
        for (size_t i = 0; i < TOD_ENDGAME_CODEX_MAX; ++i)
            count += (discovered >> i) & 1u;
        snprintf(title, sizeof title, "Holy Grail Codex [X]");
        snprintf(hint, sizeof hint, "Discovered %zu/%d", count, TOD_ENDGAME_CODEX_MAX);
        cols = 2;
        rows = TOD_ENDGAME_CODEX_MAX / cols;
        break;
    }
    default:
        snprintf(title, sizeof title, "Controls [F1]");
        rows = sizeof help / sizeof help[0];
        break;
    }
    int32_t step = wv->font.glyph_h + 3, w = c->w < 580 ? c->w : 580;
    if (mode == QUESTS && c->h >= 148 + (int32_t)rows + 3 && step > (c->h - 148) / ((int32_t)rows + 3))
        step = (c->h - 148) / ((int32_t)rows + 3);
    int32_t h = (2 + (mode == QUESTS) + (mode == INV)) * step + (int32_t)rows * step + 8;
    int32_t x = (c->w - w) / 2, y = h < c->h ? (c->h - h) / 2 : 0;
    tod_canvas_fill_rect(c, x, y, w, h, 26, 30, 42, 255);
    tod_canvas_frame_rect(c, x, y, w, h, 171, 146, 87, 255);
    if (mode == SERVICE && wv->show_service != 2 && wv->ui.shogun_frame.rgba)
        tod_canvas_blit_s8_alpha(c, x + w - (int32_t)wv->ui.shogun_frame.width - 4,
                                 y + 2, &wv->ui.shogun_frame, 100, 255, 255, 255);
    wv_fit_text(f, title, w - 16);
    wv_fit_text(f, hint, w - 16);
    wv_text(c, f, x + 8, y + 4, title);
    wv_text(c, f, x + 8, y + step + 4, hint);
    for (size_t col = 0; col < cols; ++col) {
        int32_t col_w = w / (int32_t)cols;
        int32_t cx = x + 8 + (int32_t)col * col_w;
        for (size_t row = 0; row < rows; ++row) {
            char line[160];
            uint8_t rgb[] = {240, 240, 240};
            size_t idx = col * rows + row;
            int32_t cy = y + (2 + (int32_t)row) * step + 4;
            if (mode == QUESTS) {
                const tod_quest_def *d = tod_quest_get_def(idx);
                tod_quest_status status = g->quests.status[idx];
                const char *tag = status == TOD_QSTAT_DONE ? "[DONE]" : status == TOD_QSTAT_ACTIVE ? "[ACTV]" : "[OPEN]";
                if (status == TOD_QSTAT_DONE) { rgb[0] = 100; rgb[1] = 210; rgb[2] = 120; }
                else if (status == TOD_QSTAT_ACTIVE) { rgb[0] = 235; rgb[1] = 193; rgb[2] = 91; }
                else { rgb[0] = rgb[1] = rgb[2] = 149; }
                snprintf(line, sizeof line, "%s %s %s  %" PRIu32 "/%" PRIu32, tag, d->code, d->title, g->quests.progress[idx], d->goal);
            } else if (mode == TACTICS) {
                static const char *const stances[] = {"Aggressive", "Neutral", "Defensive", "Hold"};
                static const char *const formations[] = {"Wedge", "Line", "Box", "Spread"};
                if (row < 4) {
                    const tod_tactic_params *p = &g->ai.params[row];
                    snprintf(line, sizeof line, "%s %s  Follow: %" PRId32 "px, Engage: %" PRId32 "px",
                             stances[row], (int)g->ai.stance == (int)row ? "[*]" : "[ ]",
                             p->max_follow_px, p->max_enemy_px);
                } else {
                    snprintf(line, sizeof line, "%s %s", formations[row - 4],
                             (int)g->ai.formation == (int)row - 4 ? "[*]" : "[ ]");
                }
            } else if (mode == SERVICE) {
                if ((int)row == wv->service_cursor)
                    tod_canvas_fill_rect(c, x + 4, cy, w - 8, step - 1, 52, 72, 75, 255);
                if (wv->show_service == 1 && row < 10) {
                    const tod_game_hero *h = row < 3 ? &g->reserves[row] : row < 7 ? &g->party[row - 3] : &g->reserves[row - 7];
                    char status[48];
                    if (h->alive) snprintf(status, sizeof status, "Alive");
                    else if (g->hardcore_enabled) snprintf(status, sizeof status, "Hardcore");
                    else snprintf(status, sizeof status, "Fallen - %" PRId32 "g", tod_services_revive_cost(h));
                    if (row < 3) snprintf(line, sizeof line, "Swap Active (%s) <-> Reserve %zu: %s Lv%" PRId32 " (%s)", g->party[g->active_hero < TOD_GAME_PARTY ? g->active_hero : 0].display_name, row + 1, h->display_name, h->level, status);
                    else snprintf(line, sizeof line, "Revive [%zu] %s Lv%" PRId32 " (%s)", row - 3, h->display_name, h->level, status);
                } else if (wv->show_service == 1) snprintf(line, sizeof line, "Open Gate Portals [P]");
                else if (wv->show_service == 2) {
                    switch (row) {
                    case 0: snprintf(line, sizeof line, "Repair All Gear (Cost: %" PRId32 "g)", tod_services_repair_cost(g)); break;
                    case 1: case 2: case 3: snprintf(line, sizeof line, "Forge %s (Cost: %" PRId32 "g)", row == 1 ? "Katana" : row == 2 ? "Bow" : "Armor", tod_services_forge_cost(g)); break;
                    case 4: snprintf(line, sizeof line, "Customize Gear + Component (Cost: 60g)"); break;
                    case 5: snprintf(line, sizeof line, "Socket Gear + Component (Cost: 75g)"); break;
                    default: snprintf(line, sizeof line, "Sell First Unequipped Bag Item"); break;
                    }
                } else {
                    switch (row) {
                    case 0: snprintf(line, sizeof line, "Heal & Cleanse Party (25g / Free if <25g)"); break;
                    case 1: snprintf(line, sizeof line, "Buy Health Potion (30g | Owned: %" PRId32 ")", g->health_potions); break;
                    case 2: snprintf(line, sizeof line, "Buy Ki Potion (35g | Owned: %" PRId32 ")", g->ki_potions); break;
                    case 3: snprintf(line, sizeof line, "Shrine Offering - Clan Shield (100g)"); break;
                    case 4: snprintf(line, sizeof line, "Buy Antidote (35g | Owned: %" PRId32 ")", g->antidote_potions); break;
                    case 5: snprintf(line, sizeof line, "Buy Restorative (120g | Owned: %" PRId32 ")", g->restorative_potions); break;
                    default: snprintf(line, sizeof line, "Revive First Fallen Samurai"); break;
                    }
                }
            } else if (mode == SPELLS) {
                const tod_spell_def *d = &g->spells.defs[idx];
                int cls = tod_spells_class_index(hero->id);
                unsigned max = cls >= 0 ? d->max_level[cls] : 0;
                snprintf(line, sizeof line, "[%s] %s Lv %u/%u (Ki: %" PRId32 ")", tod_element_name(d->element), d->display_name, hero->spell_lvl[idx], max, tod_spells_mana_cost(d, hero->spell_lvl[idx] ? hero->spell_lvl[idx] : 1));
                if (hero->selected_spell == idx) tod_canvas_fill_rect(c, cx - 2, cy, col_w - 12, step - 1, 52, 72, 75, 255);
                wv_fit_text(f, line, col_w - 44);
                if (tod_spells_can_upgrade(g, owner, (tod_spell_id)idx)) wv_text(c, f, x + (int32_t)col * col_w + col_w - 28, cy, "[+]");
            } else if (mode == INV) {
                const tod_game_item *item = &g->inv[idx];
                bool gear = item->occupied && (item->kind == TOD_LOOT_SWORD || item->kind == TOD_LOOT_BOW || item->kind == TOD_LOOT_ARMOR || item->equipped_by >= 0);
                if (gear) snprintf(line, sizeof line, "[%s] %s", tod_equip_slot_name(item->equip_slot), item->name);
                else snprintf(line, sizeof line, "[%02zu] %s", idx + 1, item->occupied ? item->name : "Empty");
                if (item->occupied) {
                    char equipped[16] = "", depth[24] = "", dmg[24] = "", arm[24] = "", tags[256];
                    if (item->equipped_by >= 0 && item->equipped_by < TOD_GAME_PARTY)
                        snprintf(equipped, sizeof equipped, " [H%d]", item->equipped_by + 1);
                    if (item->kind == TOD_LOOT_WAYSTONE)
                        snprintf(depth, sizeof depth, " (D%" PRIu32 ")", item->waystone_depth);
                    if (item->bonus_dmg)
                        snprintf(dmg, sizeof dmg, " %+" PRId32 " Dmg", item->bonus_dmg);
                    if (item->bonus_arm)
                        snprintf(arm, sizeof arm, " %+" PRId32 " Arm", item->bonus_arm);
                    if (gear) {
                        if (item->req_str > 0 || item->req_dex > 0 || item->req_level > 1)
                            snprintf(tags, sizeof tags, "%s%s %u/%u Req S%d D%d L%d%s%s%s%s", dmg, arm, item->durability, item->max_durability, item->req_str, item->req_dex, item->req_level, equipped, depth, item->affix_tag[0] ? " " : "", item->affix_tag);
                        else snprintf(tags, sizeof tags, " %u/%u%s%s%s%s%s%s", item->durability, item->max_durability, equipped, dmg, arm, depth, item->affix_tag[0] ? " " : "", item->affix_tag);
                    } else snprintf(tags, sizeof tags, "%s%s%s%s%s%s",
                             depth, equipped, dmg, arm, item->affix_tag[0] ? " " : "", item->affix_tag);
                    int32_t limit = col_w - 16;
                    int32_t tags_w = wv_fit_text(f, tags, limit / 2);
                    wv_fit_text(f, line, limit - tags_w);
                    strncat(line, tags, sizeof line - strlen(line) - 1);
                    wv_rarity_rgb(item->rarity, rgb);
                }
            } else if (mode == STATS) {
                switch (row) {
                case 0: snprintf(line, sizeof line, "Name: %s", hero->display_name); break;
                case 1: snprintf(line, sizeof line, "Class: %s", hero->id[0] ? hero->id : "Samurai"); break;
                case 2: case 3: case 4: case 5: case 6: {
                    const char *names[] = {"STR", "DEX", "VIT", "CHA", "KI"};
                    int32_t values[] = {hero->str, hero->dex, hero->vit, hero->charisma, hero->max_ki};
                    snprintf(line, sizeof line, "%s: %" PRId32 " %s", names[row - 2], values[row - 2], hero->stat_points ? "[+]" : "");
                    break;
                }
                case 7: snprintf(line, sizeof line, "Stat Points: %u  Spell Points: %u", hero->stat_points, hero->spell_points); break;
                case 8: snprintf(line, sizeof line, "Level: %" PRId32 "  HP: %" PRId32 "/%" PRId32, hero->level, hero->hp, hero->max_hp); break;
                default: {
                    static const char *const tags[] = {"Wpn", "Head", "Body", "Arms", "Legs", "Amul"};
                    size_t first = (row - 9) * 3;
                    snprintf(line, sizeof line, "%s", row == 9 ? "Paperdoll Equipped: " : "                    ");
                    for (size_t s = first; s < first + 3; ++s) {
                        bool equipped = false;
                        for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i)
                            if (g->inv[i].occupied && g->inv[i].equipped_by == owner && g->inv[i].equip_slot == s) equipped = true;
                        char part[24];
                        snprintf(part, sizeof part, "[%s]%s ", tags[s], equipped ? "*" : "-");
                        strncat(line, part, sizeof line - strlen(line) - 1);
                    }
                    break;
                }
                }
            } else if (mode == PORTALS) {
                const tod_game_gate *gate = &g->gates[row];
                if (row < 4)
                    snprintf(line, sizeof line, "[%zu] %s -> %s", row + 1, gate->label, gate->level_name);
                else
                    snprintf(line, sizeof line, "%s -> %s", gate->label, gate->level_name);
            } else if (mode == STASH) {
                const tod_endgame_item_record *item = g->profile ? &g->profile->stash[idx] : NULL;
                bool occupied = item && item->occupied;
                snprintf(line, sizeof line, "[%02zu] %s", idx + 1, occupied ? item->name : "Empty");
                if (occupied)
                    wv_rarity_rgb(item->rarity, rgb);
            } else if (mode == CUBE) {
                tod_canvas_fill_rect(c, x + 4, cy, w - 8, step - 1, 41, 46, 60, 255);
                snprintf(line, sizeof line, "%s", recipes[row]);
            } else if (mode == CODEX) {
                const tod_endgame_codex_def *entry = tod_endgame_codex_get((uint8_t)idx);
                bool found = (discovered & (UINT32_C(1) << idx)) != 0;
                snprintf(line, sizeof line, "%s %s", found ? "[OK]" : "[  ]", entry ? entry->name : "");
                if (found)
                    wv_rarity_rgb(TOD_RARITY_UNIQUE, rgb);
                else
                    rgb[0] = rgb[1] = rgb[2] = 149;
            } else {
                snprintf(line, sizeof line, "%s", help[row]);
            }
            if (mode == STATS && row < 7) {
                char detail[96];
                switch (row) {
                case 0: snprintf(detail, sizeof detail, "Ki: %" PRId32 "/%" PRId32, hero->ki, hero->max_ki); break;
                case 1: snprintf(detail, sizeof detail, "Weapon: %" PRId32 "-%" PRId32, hero->weapon_min, hero->weapon_max); break;
                case 2: snprintf(detail, sizeof detail, "Armor: %" PRId32, hero->armor_def); break;
                case 3: snprintf(detail, sizeof detail, "Gold: %" PRId32, g->gold); break;
                case 4: snprintf(detail, sizeof detail, "Kills: %" PRIu32, g->kills); break;
                case 5: snprintf(detail, sizeof detail, "Res F:%d W:%d E:%d",
                                  hero->status.resist[TOD_ELEM_FIRE], hero->status.resist[TOD_ELEM_WATER],
                                  hero->status.resist[TOD_ELEM_EARTH]); break;
                default: snprintf(detail, sizeof detail, "Res L:%d D:%d",
                                  hero->status.resist[TOD_ELEM_LIGHTNING],
                                  hero->status.resist[TOD_ELEM_DARK]); break;
                }
                wv_fit_text(f, line, col_w / 2 - 16);
                wv_fit_text(f, detail, col_w - col_w / 2 - 16);
                wv_text_rgba(c, f, cx + col_w / 2, cy, detail, rgb[0], rgb[1], rgb[2]);
            } else wv_fit_text(f, line, col_w - 16);
            wv_text_rgba(c, f, cx, cy, line, rgb[0], rgb[1], rgb[2]);
            if ((mode == INV && (int)idx == wv->inv_cursor) ||
                (mode == STASH && (int)idx == wv->stash_cursor) ||
                (mode == SPELLS && (int)idx == wv->spell_cursor) ||
                (mode == TACTICS && (int)idx == wv->tactics_cursor))
                tod_canvas_frame_rect(c, cx - 2, cy - 1, col_w - 12, step, 235, 193, 91, 200);
        }
    }
    if (mode == INV) {
        char delta[96]; uint8_t rgb[3];
        if (wv_inv_delta(g, owner, wv->inv_cursor, delta, sizeof delta, rgb))
            wv_text_rgba(c, f, x + 8, y + (2 + (int32_t)rows) * step + 4, delta, rgb[0], rgb[1], rgb[2]);
    }
    if (mode == QUESTS) {
        const tod_game_hero *active = &g->party[g->active_hero < TOD_GAME_PARTY ? g->active_hero : 0];
        char summary[200], line[256];
        tod_quests_personal_summary(g->has_vfs ? g->vfs : NULL, active->id, summary, sizeof summary);
        snprintf(line, sizeof line, "Personal Quest (%s): %s", active->id, summary);
        wv_fit_text(f, line, w - 16);
        wv_text(c, f, x + 8, y + (2 + (int32_t)rows) * step + 4, line);
    }
}

static void wv_blit_s8_clip(tod_canvas *c, int32_t dst_x, int32_t dst_y,
                             const tod_s8_image *img, int32_t cx, int32_t cy,
                             int32_t cw, int32_t ch)
{
    if (!c || !c->rgba || !img || !img->rgba || cw <= 0 || ch <= 0)
        return;
    int32_t x0 = cx < 0 ? 0 : cx;
    int32_t y0 = cy < 0 ? 0 : cy;
    int32_t x1 = (int64_t)cx + cw > c->w ? c->w : cx + cw;
    int32_t y1 = (int64_t)cy + ch > c->h ? c->h : cy + ch;
    if (x0 >= x1 || y0 >= y1)
        return;
    tod_canvas sub = {
        c->rgba + (size_t)y0 * c->stride + (size_t)x0 * 4u,
        x1 - x0,
        y1 - y0,
        c->stride
    };
    tod_canvas_blit_s8(&sub, dst_x - x0, dst_y - y0, img, false, 255, 255, 255);
}

static size_t wv_hero_class_idx(const char *id)
{
    static const char *const names[7] = {"Leader", "Swordsman", "Archer", "Wizard", "Berserker", "Brick", "Ninja"};
    for (size_t i = 0; id && i < 7; ++i)
        if (strcmp(id, names[i]) == 0) return i;
    return 0;
}

static size_t wv_hero_head_idx(const char *id)
{
    static const char *const names[7] = {
        "Leader", "Swordsman", "Archer", "Wizard", "Brick", "Ninja", "Berserker"
    };
    if (!id)
        return 0;
    for (size_t i = 0; i < 7; ++i) {
        if (strcmp(id, names[i]) == 0)
            return i;
    }
    return 0;
}

static void wv_options_render(const tod_world_view *wv, tod_canvas *c)
{
    static const char *const labels[TOD_OPT_SLOT_BASE] = {
        "Display", "Fullscreen", "VSync", "Master Vol",
        "Music Vol", "SFX Vol", "Mute", "EAX Reverb", "Prompts", "Auto Loot"
    };
    static const char *const displays[TOD_DISP_COUNT] = {
        [TOD_DISP_SHARP] = "Pixel", [TOD_DISP_LINEAR] = "Linear",
        [TOD_DISP_SHARP2X] = "Sharp 2x", [TOD_DISP_CRT] = "CRT"
    };
    static const char *const prompts[] = {"Auto", "On", "Off"};
    static const char *const reverb[] = {"Auto", "Hall", "Cavern", "Outdoor", "Sanctum", "Off"};
    const tod_wv_options_state *opt = &wv->opt_state;
    char master[16], music[16], sfx[16];
    snprintf(master, sizeof master, "%d%%", opt->master_vol);
    snprintf(music, sizeof music, "%d%%", opt->music_vol);
    snprintf(sfx, sizeof sfx, "%d%%", opt->sfx_vol);
    const char *const values[TOD_OPT_SLOT_BASE] = {
        displays[(unsigned)opt->display_mode < TOD_DISP_COUNT ? opt->display_mode : TOD_DISP_SHARP2X],
        opt->fullscreen ? "On" : "Off", opt->vsync ? "On" : "Off",
        master, music, sfx, opt->muted ? "On" : "Off",
        reverb[opt->reverb_mode < 0 ? 0 : opt->reverb_mode > 5 ? 5 : opt->reverb_mode],
        prompts[(unsigned)opt->prompts_mode <= TOD_PROMPTS_OFF ? opt->prompts_mode : TOD_PROMPTS_AUTO],
        opt->auto_loot ? "On" : "Off"
    };
    wv_rect box = wv_options_box(c->w, c->h);
    int32_t row_h = wv_option_row_height(box);
    const tod_font *f = wv_ui_font(wv);
    if (f->glyph_h > row_h - 4 || tod_font_measure_text(f, "[X]", 1) > 36 ||
        tod_font_measure_text(f, "[<]", 1) > 40 || tod_font_measure_text(f, "[>]", 1) > 40 ||
        tod_font_measure_text(f, "[Load]", 1) > 72 || tod_font_measure_text(f, "[Save]", 1) > 72)
        f = &wv->font;
    if (box.w < 400 || f->glyph_h > row_h - 4)
        f = wv->compact_font.alpha ? &wv->compact_font : &wv->font;
    int32_t left = box.x + 16, right = box.x + box.w;
    int32_t text_dy = (row_h - f->glyph_h) / 2;
    int32_t slots_y = box.h < WV_OPTIONS_HEIGHT
                    ? wv_option_row_y(box, TOD_OPT_SLOT_BASE) - wv_option_step(box)
                    : box.y + 329;
    tod_canvas_fill_rect(c, 0, 0, c->w, c->h, 0, 0, 0, 148);
    tod_canvas_fill_rect(c, box.x, box.y, box.w, box.h, 16, 14, 12, 255);
    tod_canvas_frame_rect(c, box.x, box.y, box.w, box.h, 156, 124, 70, 255);
    tod_canvas_frame_rect(c, box.x + 3, box.y + 3, box.w - 6, box.h - 6, 84, 66, 38, 255);
    wv_text_rgba(c, f, left + 6, wv_option_row_y(box, -1) + text_dy, "OPTIONS & SAVE SLOTS", 235, 193, 91);
    wv_text_rgba(c, f, left + 6, slots_y + text_dy, "Save Slots", 235, 193, 91);

    for (int row = 0; row < TOD_OPT_RESUME; ++row) {
        int32_t y = wv_option_row_y(box, row);
        bool selected = wv->options_cursor == row;
        if (selected) {
            tod_canvas_fill_rect(c, left, y, box.w - 32, row_h, 55, 43, 26, 255);
            tod_canvas_frame_rect(c, left, y, box.w - 32, row_h, 235, 193, 91, 220);
        }
        if (row < TOD_OPT_SLOT_BASE) {
            int32_t value_width = tod_font_measure_text(f, values[row], 1);
            wv_text_rgba(c, f, left + 6, y + text_dy, labels[row], 234, 226, 206);
            wv_text_rgba(c, f, right - 138 - value_width / 2, y + text_dy, values[row], 234, 226, 206);
        } else {
            int slot = row - TOD_OPT_SLOT_BASE;
            const tod_wv_save_slot_info *info = &opt->slots[slot];
            char line[64];
            snprintf(line, sizeof line, "Slot %d: %.48s", slot + 1, info->occupied ? info->summary : "Empty");
            line[strcspn(line, "\r\n")] = '\0';
            wv_fit_text(f, line, box.w - 204);
            wv_text_rgba(c, f, left + 6, y + text_dy, line, 234, 226, 206);
        }
    }

    for (size_t i = 0; i < sizeof wv_option_buttons / sizeof wv_option_buttons[0]; ++i) {
        const wv_option_button *button = &wv_option_buttons[i];
        int32_t label_width = tod_font_measure_text(f, button->label, 1);
        for (int row = button->first_row; row <= button->last_row; ++row) {
            wv_rect r = wv_option_button_rect(box, button, row);
            bool enabled = wv_option_button_enabled(opt, button->hit, row);
            bool active = enabled && ((row >= TOD_OPT_RESUME && wv->options_cursor == row) ||
                          wv_hit_rect(wv->mouse_x, wv->mouse_y, r.x, r.y, r.w, r.h));
            tod_canvas_fill_rect(c, r.x, r.y, r.w, r.h, active ? 71 : 32, active ? 55 : 27, 21, 255);
            tod_canvas_frame_rect(c, r.x, r.y, r.w, r.h,
                                  active ? 235 : enabled ? 128 : 64,
                                  active ? 193 : enabled ? 102 : 57,
                                  active ? 91 : enabled ? 58 : 46, 255);
            wv_text_rgba(c, f, r.x + (r.w - label_width) / 2, r.y + text_dy, button->label,
                         enabled ? 234 : 118, enabled ? 226 : 112, enabled ? 206 : 97);
        }
    }
}

static void wv_prompt_strip(const tod_world_view *wv, tod_canvas *c, const tod_game *g, int32_t hud_top)
{
    if (wv_any_modal(wv) ||
        (wv->opt_state.prompts_mode != TOD_PROMPTS_ON &&
         !(wv->opt_state.prompts_mode == TOD_PROMPTS_AUTO &&
           (wv->prompt_state.connected_pads > 0 || g->coop_players > 1))))
        return;
    char line[96] = "Stick/DPad:Move  A:Attack  B:Use  Start:Menu";
    if (g->coop_players > 1) {
        size_t used = strlen(line);
        for (int i = 0; i < g->coop_players && i < TOD_GAME_PARTY; ++i) {
            const char *owner = i == 0 ? "KB" : wv->prompt_state.seat_owner[i] >= 0 ? "PAD" : "--";
            used += (size_t)snprintf(line + used, sizeof line - used, "  P%d:%s", i + 1, owner);
        }
    }
    const tod_font *f = &wv->font;
    int32_t w = wv_fit_text(f, line, (c->w < 800 ? c->w : 800) - 24) + 16;
    int32_t x = (c->w - w) / 2, y = hud_top - 22;
    tod_canvas_fill_rect(c, x, y, w, 18, 12, 11, 10, 175);
    wv_text_rgba(c, f, x + 8, y + (18 - f->glyph_h) / 2, line, 228, 220, 198);
}

static void wv_blit_fit_rgba(tod_canvas *c, int32_t x, int32_t y, int32_t w, int32_t h, const tod_s8_image *img)
{
    if (!c || !c->rgba || !img || !img->rgba || !img->width || !img->height || w <= 0 || h <= 0)
        return;
    if ((int32_t)img->width <= w && (int32_t)img->height <= h) {
        tod_canvas_blit_rgba(c, x + (w - (int32_t)img->width) / 2, y + (h - (int32_t)img->height) / 2,
                             img->rgba, img->width, img->height, (size_t)img->width * 4u, false, 255, 255, 255);
        return;
    }
    int32_t dw = w, dh = h;
    if ((int64_t)img->width * h > (int64_t)img->height * w) {
        dh = (int32_t)((int64_t)w * img->height / img->width);
        if (dh <= 0) dh = 1;
    } else {
        dw = (int32_t)((int64_t)h * img->width / img->height);
        if (dw <= 0) dw = 1;
    }
    int32_t dx = x + (w - dw) / 2;
    int32_t dy = y + (h - dh) / 2;
    for (int32_t yy = 0; yy < dh; ++yy) {
        int32_t cy = dy + yy;
        if (cy < 0 || cy >= c->h) continue;
        int32_t sy = (int32_t)((int64_t)yy * img->height / dh);
        if (sy < 0) sy = 0;
        if (sy >= (int32_t)img->height) sy = (int32_t)img->height - 1;
        const uint8_t *src_row = img->rgba + (size_t)sy * (size_t)img->width * 4u;
        uint8_t *dst_row = c->rgba + (size_t)cy * c->stride;
        for (int32_t xx = 0; xx < dw; ++xx) {
            int32_t cx = dx + xx;
            if (cx < 0 || cx >= c->w) continue;
            int32_t sx = (int32_t)((int64_t)xx * img->width / dw);
            if (sx < 0) sx = 0;
            if (sx >= (int32_t)img->width) sx = (int32_t)img->width - 1;
            const uint8_t *s = src_row + (size_t)sx * 4u;
            uint8_t sa = s[3];
            if (sa == 0) continue;
            uint8_t *d = dst_row + (size_t)cx * 4u;
            if (sa == 255) {
                d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255;
            } else {
                uint32_t a = sa, inv_a = 255u - a;
                d[0] = (uint8_t)((s[0] * a + d[0] * inv_a + 127u) / 255u);
                d[1] = (uint8_t)((s[1] * a + d[1] * inv_a + 127u) / 255u);
                d[2] = (uint8_t)((s[2] * a + d[2] * inv_a + 127u) / 255u);
                d[3] = (uint8_t)(d[3] + a - (d[3] * a + 127u) / 255u);
            }
        }
    }
}

static void wv_tooltip_box(tod_canvas *c, const tod_font *f, int32_t ax, int32_t ay, const char *title, const char *sub, const uint8_t title_rgb[3])
{
    if (!c || !f || !title) return;
    int32_t tw = tod_font_measure_text(f, title, 1);
    int32_t sw = sub ? tod_font_measure_text(f, sub, 1) : 0;
    int32_t bw = (tw > sw ? tw : sw) + 20;
    if (bw < 140) bw = 140;
    int32_t bh = sub ? 42 : 26;
    int32_t bx = ax - bw / 2;
    int32_t by = ay - bh - 10;
    if (by < 4) by = ay + 36;
    if (bx + bw > c->w - 4) bx = c->w - bw - 4;
    if (by + bh > c->h - 4) by = c->h - bh - 4;
    if (bx < 4) bx = 4;
    if (by < 4) by = 4;
    tod_canvas_fill_rect(c, bx, by, bw, bh, 12, 11, 10, 232);
    tod_canvas_frame_rect(c, bx, by, bw, bh, 178, 148, 78, 240);
    uint8_t tr = title_rgb ? title_rgb[0] : 238;
    uint8_t tg = title_rgb ? title_rgb[1] : 212;
    uint8_t tb = title_rgb ? title_rgb[2] : 148;
    wv_text_rgba(c, f, bx + (bw - tw) / 2, by + 5, title, tr, tg, tb);
    if (sub) {
        wv_text_rgba(c, f, bx + (bw - sw) / 2, by + 22, sub, 198, 192, 174);
    }
}

static void wv_gear_subtitle(char *sub, size_t size, const tod_game_item *item)
{
    char dmg[24] = "", arm[24] = "", req[64] = "", depth[24] = "";
    if (item->bonus_dmg) snprintf(dmg, sizeof dmg, "  %+" PRId32 " dmg", item->bonus_dmg);
    if (item->bonus_arm) snprintf(arm, sizeof arm, "  %+" PRId32 " arm", item->bonus_arm);
    if (item->req_str > 0 || item->req_dex > 0 || item->req_level > 1)
        snprintf(req, sizeof req, "  Req S%d D%d L%d", item->req_str, item->req_dex, item->req_level);
    if (item->kind == TOD_LOOT_WAYSTONE)
        snprintf(depth, sizeof depth, "  D%" PRIu32, item->waystone_depth);
    snprintf(sub, size, "Dur %u/%u%s%s%s%s%s%s", item->durability, item->max_durability, req, dmg, arm, depth, item->affix_tag[0] ? "  " : "", item->affix_tag);
}

static void wv_orig_modal_render(const tod_world_view *wv, tod_canvas *c, const tod_game *g)
{
    static const char *const help[] = {
        "Mouse Move/Attack | WASD/Arrows Move", "1-4 Hero | Space Attack",
        "H Health | J Ki | K Spells | E/RClick Cast", "G Pickup | U Stairs/Talk",
        "I Inventory | C Stats/Cube | P Portals | F1 Help", "F5 Save | F9 Load",
        "[Alt/L] Loot Filter | [V] Vault | [X] Codex | [R] Reset",
        "O / Esc: Options & Save Slots",
        "F11 / Shift+F11 / F12: Fullscreen / Display / Shot",
        "Gamepad: Stick Move, A Attack, B Use, Start Menu"
    };
    static const char *const recipes[] = {
        "[1] 3 Components -> Radiant Core", "[2] Gear + Component -> Reforge",
        "[3] 3 Waystones -> Abyssal Waystone", "[4] 3 Uber Frags -> Open Uber Portal"
    };
    const tod_font *f = wv_ui_font(wv);
    const tod_font *sf = wv_ui_font(wv);
    int32_t ox, oy, bx, by, bw, bh;
    wv_orig_origin(c->w, c->h, &ox, &oy);
    wv_orig_modal_box(wv, ox, oy, &bx, &by, &bw, &bh);
    int owner = (wv->inv_target_hero >= 0 && wv->inv_target_hero < TOD_GAME_PARTY)
                ? wv->inv_target_hero : (int)g->active_hero;
    if (owner < 0 || owner >= TOD_GAME_PARTY)
        owner = 0;
    const tod_game_hero *oh = &g->party[owner];

    if (wv->show_inv) {
        int32_t ibx = ox + 400, iby = oy;
        tod_canvas_blit_s8(c, ibx, iby, &wv->ui.inv_bg, false, 255, 255, 255);
        char delta[96]; uint8_t delta_rgb[3];
        if (wv_inv_delta(g, owner, wv->inv_cursor, delta, sizeof delta, delta_rgb))
            wv_text_rgba(c, sf, ibx + 20, iby + 495, delta, delta_rgb[0], delta_rgb[1], delta_rgb[2]);
        wv_text_rgba(c, sf, ibx + 20, iby + 510, "RMB: Equip/Use | Shift+Click: Stash/Sell", 198, 192, 174);
        size_t cls = wv_hero_head_idx(oh->id);
        tod_canvas_blit_s8(c, ibx + 26, iby + 25, &wv->ui.heads[cls][oh->alive ? 0 : 1],
                           false, 255, 255, 255);
        tod_canvas_blit_s8(c, ibx + 20, iby + 107, &wv->ui.prv_nxt_frame, false, 255, 255, 255);
        tod_canvas_blit_s8(c, ibx + 20, iby + 107, &wv->ui.btn_prev, false, 255, 255, 255);
        tod_canvas_blit_s8(c, ibx + 52, iby + 107, &wv->ui.btn_next, false, 255, 255, 255);
        tod_canvas_blit_s8(c, ibx + 28, iby + 163, &wv->ui.btn_blacksmith, false, 255, 255, 255);
        tod_canvas_blit_s8(c, ibx + 28, iby + 220, &wv->ui.btn_priest, false, 255, 255, 255);
        tod_canvas_blit_s8(c, ibx + 28, iby + 276, &wv->ui.btn_cancel_l, false, 255, 255, 255);
        tod_canvas_blit_s8(c, ibx + 112, iby + 105, &wv->ui.inv_hl, false, 255, 255, 255);

        const tod_s8_image *wpn_img = oh->weapon_class == TOD_WEAPON_BOW ? &wv->ui.inv_wpn_bow
            : (oh->weapon_class == TOD_WEAPON_POLEARM ? &wv->ui.inv_wpn_staff : &wv->ui.inv_wpn_katana);
        wv_blit_fit_rgba(c, ibx + 112, iby + 105, 73, 106, wpn_img);

        if (oh->armor_def > 0) {
            wv_blit_fit_rgba(c, ibx + 208, iby + 105, 73, 106, &wv->ui.inv_arm_cloth);
        }

        for (size_t idx = 0; idx < TOD_GAME_INV_MAX; ++idx) {
            int col = (int)(idx % 10);
            int row = (int)(idx / 10);
            int32_t cx = ibx + 20 + col * 35;
            int32_t cy = iby + 322 + row * 43;
            const tod_game_item *item = &g->inv[idx];
            if (item->occupied) {
                const tod_s8_image *icon = NULL;
                if (item->kind == TOD_LOOT_BOW) icon = &wv->ui.inv_wpn_bow;
                else if (item->kind == TOD_LOOT_ARMOR) icon = &wv->ui.inv_arm_cloth;
                else if (item->kind == TOD_LOOT_HP_POTION) icon = &wv->ui.pot_hp;
                else if (item->kind == TOD_LOOT_KI_POTION) icon = &wv->ui.pot_ki;
                else if (item->kind == TOD_LOOT_GOLD) icon = &wv->ui.loot_gold;
                else icon = &wv->ui.inv_wpn_katana;

                if (icon && icon->rgba) {
                    wv_blit_fit_rgba(c, cx + 1, cy + 1, 33, 41, icon);
                } else {
                    tod_canvas_fill_rect(c, cx + 10, cy + 14, 15, 15, 180, 160, 100, 255);
                }

                if (item->rarity > TOD_RARITY_NORMAL) {
                    uint8_t rgb[3];
                    wv_rarity_rgb(item->rarity, rgb);
                    tod_canvas_frame_rect(c, cx + 1, cy + 1, 33, 41, rgb[0], rgb[1], rgb[2], 180);
                }
                if ((int)idx == wv->inv_cursor) {
                    tod_canvas_frame_rect(c, cx, cy, 35, 43, 235, 193, 91, 240);
                }
                if (item->equipped_by == owner) {
                    wv_text_rgba(c, sf, cx + 25, cy + 2, "E", 238, 212, 148);
                }
            }
        }

        if (g->health_potions > 0) {
            int32_t cx = ibx + 20, cy = iby + 322 + 3 * 43;
            wv_blit_fit_rgba(c, cx + 1, cy + 1, 33, 41, &wv->ui.pot_hp);
            char num[16];
            snprintf(num, sizeof num, "%d", (int)g->health_potions);
            wv_text_rgba(c, sf, cx + 2, cy + 28, num, 255, 220, 220);
        }
        if (g->ki_potions > 0) {
            int32_t cx = ibx + 20 + 35, cy = iby + 322 + 3 * 43;
            wv_blit_fit_rgba(c, cx + 1, cy + 1, 33, 41, &wv->ui.pot_ki);
            char num[16];
            snprintf(num, sizeof num, "%d", (int)g->ki_potions);
            wv_text_rgba(c, sf, cx + 2, cy + 28, num, 220, 220, 255);
        }

        int32_t mx = wv->mouse_x, my = wv->mouse_y;
        if (wv_hit_rect(mx, my, ibx + 112, iby + 105, 73, 106)) {
            char title[96], sub[128];
            const tod_game_item *equipped = NULL;
            for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i)
                if (g->inv[i].occupied && g->inv[i].equipped_by == owner && g->inv[i].equip_slot == TOD_SLOT_WEAPON) { equipped = &g->inv[i]; break; }
            snprintf(sub, sizeof sub, "Damage %" PRId32 "-%" PRId32, oh->weapon_min, oh->weapon_max);
            snprintf(title, sizeof title, "%s", oh->is_ranged ? (oh->weapon_class == TOD_WEAPON_BOW ? "Bow" : "Staff") : "Katana");
            if (equipped) {
                snprintf(title, sizeof title, "[%s] %s", tod_equip_slot_name(equipped->equip_slot), equipped->name);
                wv_gear_subtitle(sub, sizeof sub, equipped);
            }
            wv_tooltip_box(c, f, mx, my, title, sub, NULL);
        } else if (wv_hit_rect(mx, my, ibx + 208, iby + 105, 73, 106) && oh->armor_def > 0) {
            char title[96] = "Armor", sub[128];
            const tod_game_item *equipped = NULL;
            for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i)
                if (g->inv[i].occupied && g->inv[i].equipped_by == owner && g->inv[i].equip_slot == TOD_SLOT_BODY) { equipped = &g->inv[i]; break; }
            snprintf(sub, sizeof sub, "Defense %" PRId32, oh->armor_def);
            if (equipped) {
                snprintf(title, sizeof title, "[%s] %s", tod_equip_slot_name(equipped->equip_slot), equipped->name);
                wv_gear_subtitle(sub, sizeof sub, equipped);
            }
            wv_tooltip_box(c, f, mx, my, title, sub, NULL);
        } else if (wv_hit_rect(mx, my, ibx + 20, iby + 322, 350, 172)) {
            int col = (mx - (ibx + 20)) / 35;
            int row = (my - (iby + 322)) / 43;
            int idx = row * 10 + col;
            if (idx >= 0 && idx < TOD_GAME_INV_MAX && g->inv[idx].occupied) {
                const tod_game_item *item = &g->inv[idx];
                uint8_t rgb[3];
                wv_rarity_rgb(item->rarity, rgb);
                char title[96], sub[128];
                bool gear = item->kind == TOD_LOOT_SWORD || item->kind == TOD_LOOT_BOW || item->kind == TOD_LOOT_ARMOR || item->equipped_by >= 0;
                if (gear) {
                    snprintf(title, sizeof title, "[%s] %s", tod_equip_slot_name(item->equip_slot), item->name);
                    wv_gear_subtitle(sub, sizeof sub, item);
                } else {
                    snprintf(title, sizeof title, "%s", item->name);
                    if (item->kind == TOD_LOOT_WAYSTONE)
                        snprintf(sub, sizeof sub, "Value %" PRId32 " Gold  D%" PRIu32 "%s%s", item->value, item->waystone_depth, item->affix_tag[0] ? "  " : "", item->affix_tag);
                    else
                        snprintf(sub, sizeof sub, "Value %" PRId32 " Gold%s%s", item->value, item->affix_tag[0] ? "  " : "", item->affix_tag);
                }
                wv_tooltip_box(c, f, mx, my, title, sub, rgb);
            }
        }
    }

    if (wv->show_stats) {
        int32_t sbx = ox, sby = oy;
        tod_canvas_blit_s8(c, sbx, sby, &wv->ui.stats_bg, false, 255, 255, 255);
        size_t cls = wv_hero_head_idx(oh->id);
        const tod_s8_image *banner = &wv->ui.class_names[wv_hero_class_idx(oh->id)];
        if (banner->rgba)
            tod_canvas_blit_s8(c, sbx + 137, sby + 53, banner, false, 255, 255, 255);
        tod_canvas_blit_s8(c, sbx + 29, sby + 17, &wv->ui.heads[cls][oh->alive ? 0 : 1],
                           false, 255, 255, 255);
        tod_canvas_blit_s8(c, sbx + 23, sby + 85, &wv->ui.prv_nxt_frame, false, 255, 255, 255);
        tod_canvas_blit_s8(c, sbx + 23, sby + 85, &wv->ui.btn_prev, false, 255, 255, 255);
        tod_canvas_blit_s8(c, sbx + 55, sby + 85, &wv->ui.btn_next, false, 255, 255, 255);
        tod_canvas_blit_s8(c, sbx + 318, sby + 384, &wv->ui.btn_cancel_r, false, 255, 255, 255);

        if (wv->ui.btn_edit.rgba) {
            tod_canvas_blit_rgba(c, sbx + 326, sby + 23, wv->ui.btn_edit.rgba, wv->ui.btn_edit.width,
                                 wv->ui.btn_edit.height, (size_t)wv->ui.btn_edit.width * 4u, false, 255, 255, 255);
        }

        char clan[32], buf[64];
        snprintf(clan, sizeof clan, "%.31s", g->display_name[0] ? g->display_name : "Mori");
        char *sp = strchr(clan, ' ');
        if (sp) *sp = '\0';
        wv_fit_text(f, clan, 88);
        wv_text_rgba(c, f, sbx + 94, sby + 27, clan, 238, 224, 190);
        wv_text_rgba(c, f, sbx + 191, sby + 27, oh->display_name, 238, 224, 190);
        if (!banner->rgba) wv_text_rgba(c, f, sbx + 137, sby + 53, oh->id[0] ? oh->id : "Samurai", 238, 224, 190);
        snprintf(buf, sizeof buf, "%" PRId32, oh->level);
        wv_text_rgba(c, f, sbx + 321, sby + 53, buf, 238, 224, 190);
        snprintf(buf, sizeof buf, "%" PRId32, oh->xp);
        wv_text_rgba(c, f, sbx + 170, sby + 78, buf, 238, 224, 190);
        snprintf(buf, sizeof buf, "%" PRId32, oh->next_xp);
        wv_text_rgba(c, f, sbx + 170, sby + 103, buf, 238, 224, 190);
        snprintf(buf, sizeof buf, "%" PRId32, oh->str);
        wv_text_rgba(c, f, sbx + 102, sby + 140, buf, 238, 224, 190);
        snprintf(buf, sizeof buf, "%" PRId32, oh->dex);
        wv_text_rgba(c, f, sbx + 102, sby + 197, buf, 238, 224, 190);
        snprintf(buf, sizeof buf, "%" PRId32, oh->vit);
        wv_text_rgba(c, f, sbx + 102, sby + 254, buf, 238, 224, 190);
        snprintf(buf, sizeof buf, "%" PRId32, oh->max_ki);
        wv_text_rgba(c, f, sbx + 102, sby + 303, buf, 238, 224, 190);
        if (oh->stat_points) {
            const int ys[] = {140, 197, 254, 303};
            for (size_t i = 0; i < sizeof ys / sizeof ys[0]; ++i)
                wv_text_rgba(c, sf, sbx + 142, sby + ys[i], "[+]", 238, 212, 148);
        }
        snprintf(buf, sizeof buf, "CHA: %" PRId32 " %s", oh->charisma, oh->stat_points ? "[+]" : "");
        wv_text_rgba(c, sf, sbx + 100, sby + 330, buf, 238, 224, 190);
        snprintf(buf, sizeof buf, "Stat Points: %u  Spell Points: %u", oh->stat_points, oh->spell_points);
        wv_text_rgba(c, sf, sbx + 95, sby + 423, buf, 238, 224, 190);
        if (oh->stat_points)
            wv_text_rgba(c, sf, sbx + 95, sby + 439,
                         wv->show_inv ? "Click [+]: Spend Pts" : "1-5 / [+]: Spend Pts",
                         238, 224, 190);
        snprintf(buf, sizeof buf, "Res F:%d W:%d E:%d L:%d D:%d",
                 oh->status.resist[TOD_ELEM_FIRE], oh->status.resist[TOD_ELEM_WATER],
                 oh->status.resist[TOD_ELEM_EARTH], oh->status.resist[TOD_ELEM_LIGHTNING],
                 oh->status.resist[TOD_ELEM_DARK]);
        wv_fit_text(sf, buf, 360);
        wv_text_rgba(c, sf, sbx + 20, sby + 468, buf, 238, 224, 190);
        {
            static const char *const tags[] = {"Wpn", "Head", "Body", "Arms", "Legs", "Amul"};
            wv_text_rgba(c, sf, sbx + 20, sby + 490, "Paperdoll Equipped:", 238, 224, 190);
            buf[0] = '\0';
            for (size_t s = 0; s < TOD_EQUIP_SLOT_COUNT; ++s) {
                bool equipped = false;
                for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i)
                    if (g->inv[i].occupied && g->inv[i].equipped_by == owner && g->inv[i].equip_slot == s) equipped = true;
                char part[16];
                snprintf(part, sizeof part, "[%s]%s", tags[s], equipped ? "*" : "-");
                strncat(buf, part, sizeof buf - strlen(buf) - 1);
            }
            wv_text_rgba(c, sf, sbx + 20, sby + 505, buf, 238, 224, 190);
        }
        snprintf(buf, sizeof buf, "%" PRId32, g->gold);
        wv_text_rgba(c, f, sbx + 102, sby + 366, buf, 235, 193, 91);
        wv_text_rgba(c, f, sbx + 212, sby + 140,
                     oh->is_ranged ? (oh->weapon_class == TOD_WEAPON_BOW ? "Bow" : "Staff") : "Katana",
                     238, 224, 190);
        snprintf(buf, sizeof buf, "%" PRId32 "-%" PRId32, oh->weapon_min, oh->weapon_max);
        wv_text_rgba(c, f, sbx + 198, sby + 159, buf, 238, 224, 190);
        snprintf(buf, sizeof buf, "%s: %" PRId32,
                     oh->weapon_class == TOD_WEAPON_BOW ? "Bow" : (oh->is_ranged ? "Magic" : "Sword"),
                     55 + oh->level * 5);
        wv_text_rgba(c, f, sbx + 214, sby + 197, buf, 238, 224, 190);
        snprintf(buf, sizeof buf, "%" PRId32, oh->armor_def);
        wv_text_rgba(c, f, sbx + 232, sby + 216, buf, 238, 224, 190);

        if (oh->hp == oh->max_hp) {
            snprintf(buf, sizeof buf, "%" PRId32, oh->hp);
        } else {
            snprintf(buf, sizeof buf, "%" PRId32 "/%" PRId32, oh->hp, oh->max_hp);
        }
        wv_text_rgba(c, f, sbx + 235, sby + 254, buf, 238, 224, 190);

        if (oh->ki == oh->max_ki) {
            snprintf(buf, sizeof buf, "%" PRId32, oh->ki);
        } else {
            snprintf(buf, sizeof buf, "%" PRId32 "/%" PRId32, oh->ki, oh->max_ki);
        }
        wv_text_rgba(c, f, sbx + 212, sby + 303, buf, 238, 224, 190);

        wv_text_rgba(c, f, sbx + 223, sby + 320, "Flame Dart", 238, 224, 190);
        wv_text_rgba(c, f, sbx + 223, sby + 336, "Fire", 238, 224, 190);
        wv_text_rgba(c, f, sbx + 216, sby + 366, "0", 238, 224, 190);
        wv_text_rgba(c, f, sbx + 247, sby + 402, "0", 238, 224, 190);
        wv_text_rgba(c, f, sbx + 154, sby + 452, "0", 238, 224, 190);
        wv_text_rgba(c, f, sbx + 154, sby + 475, "0", 238, 224, 190);
        wv_text_rgba(c, f, sbx + 347, sby + 452, "0", 238, 224, 190);
        wv_text_rgba(c, f, sbx + 350, sby + 475, "0", 238, 224, 190);
    }

    if (wv->show_inv || wv->show_stats)
        return;

    if (wv->show_portals) {
        uint8_t page = wv_portal_page(wv, g);
        size_t base = (size_t)page * 5u;
        tod_canvas_blit_s8(c, bx, by, &wv->ui.teleport_bg, false, 255, 255, 255);
        for (int t = 0; t < 4; ++t) {
            tod_canvas_blit_s8(c, bx + 13 + t * 62, by + 443, &wv->ui.teleport_tabs[t], false, 255, 255, 255);
            if (t == (int)page)
                tod_canvas_frame_rect(c, bx + 13 + t * 62, by + 443, 58, 42, 235, 193, 91, 240);
        }
        tod_canvas_blit_s8(c, bx + 302, by + 454, &wv->ui.btn_cancel_r, false, 255, 255, 255);
        for (size_t slot = 0; slot < 5 && base + slot < g->gate_count; ++slot) {
            const tod_game_gate *gate = &g->gates[base + slot];
            int32_t ry = by + 21 + (int32_t)slot * 83;
            tod_canvas_blit_s8(c, bx + 7, ry, &wv->ui.teleport_icon_citadel, false, 255, 255, 255);
            char line[96];
            if (slot < 4)
                snprintf(line, sizeof line, "[%zu] %s", slot + 1, gate->label);
            else
                snprintf(line, sizeof line, "%s", gate->label);
            wv_fit_text(f, line, 245);
            wv_text_rgba(c, f, bx + 131, ry + 24, line, 238, 212, 148);
        }
        return;
    }

    if (wv->show_cube) {
        tod_canvas_fill_rect(c, bx + 4, by + 4, bw - 8, bh - 8, 12, 11, 10, 232);
        tod_canvas_blit_s8(c, bx, by, &wv->ui.dialog_med, false, 255, 255, 255);
        tod_canvas_frame_rect(c, bx + 1, by + 1, bw - 2, bh - 2, 156, 124, 70, 240);
        tod_canvas_frame_rect(c, bx + 3, by + 3, bw - 6, bh - 6, 84, 66, 38, 240);
        tod_canvas_fill_rect(c, bx + 22, by + 18, bw - 44, bh - 36, 16, 14, 12, 220);
        tod_canvas_frame_rect(c, bx + 22, by + 18, bw - 44, bh - 36, 128, 102, 58, 225);
        wv_text_rgba(c, f, bx + 32, by + 28, "Horadric Cube [C]  (Press [1-4] or Click Recipe)", 235, 193, 91);
        for (size_t row = 0; row < 4; ++row) {
            int32_t ry = by + 56 + (int32_t)row * 18;
            tod_canvas_fill_rect(c, bx + 32, ry, bw - 64, 16, 28, 25, 21, 225);
            wv_text_rgba(c, sf, bx + 38, ry + 3, recipes[row], 234, 226, 206);
        }
        tod_canvas_blit_s8(c, bx + 548, by + 132, &wv->ui.btn_cancel_r, false, 255, 255, 255);
        return;
    }

    tod_canvas_fill_rect(c, bx + 4, by + 4, bw - 8, bh - 8, 12, 11, 10, 232);
    tod_canvas_blit_s8(c, bx, by, &wv->ui.dialog_big, false, 255, 255, 255);
    tod_canvas_frame_rect(c, bx + 1, by + 1, bw - 2, bh - 2, 156, 124, 70, 240);
    tod_canvas_frame_rect(c, bx + 3, by + 3, bw - 6, bh - 6, 84, 66, 38, 240);
    tod_canvas_fill_rect(c, bx + 24, by + 22, bw - 48, bh - 56, 16, 14, 12, 222);
    tod_canvas_frame_rect(c, bx + 24, by + 22, bw - 48, bh - 56, 128, 102, 58, 225);
    if (wv->show_stash) {
        wv_text_rgba(c, f, bx + 32, by + 34, "Shared Vault [V]", 235, 193, 91);
        wv_text_rgba(c, sf, bx + 32, by + 54, "Arrows/Click + Enter/U or [1..4] withdraw | [I] Inventory", 196, 186, 158);
        const size_t rows = TOD_ENDGAME_STASH_MAX / 2;
        for (size_t col = 0; col < 2; ++col) {
            int32_t cx = bx + 36 + (int32_t)col * 280;
            for (size_t row = 0; row < rows; ++row) {
                size_t idx = col * rows + row;
                const tod_endgame_item_record *item = g->profile ? &g->profile->stash[idx] : NULL;
                bool occupied = item && item->occupied;
                char line[96];
                uint8_t rgb[3] = {120, 114, 102};
                snprintf(line, sizeof line, "[%02zu] %s", idx + 1, occupied ? item->name : "Empty");
                if (occupied)
                    wv_rarity_rgb(item->rarity, rgb);
                wv_fit_text(sf, line, 268);
                int32_t cy = by + 76 + (int32_t)row * 18;
                wv_text_rgba(c, sf, cx, cy + 3, line, rgb[0], rgb[1], rgb[2]);
                if ((int)idx == wv->stash_cursor)
                    tod_canvas_frame_rect(c, cx - 3, cy, 272, 17, 235, 193, 91, 220);
            }
        }
    } else if (wv->show_codex) {
        uint32_t discovered = g->profile ? g->profile->codex_discovered : 0;
        size_t count = 0;
        for (size_t i = 0; i < TOD_ENDGAME_CODEX_MAX; ++i)
            count += (discovered >> i) & 1u;
        char sub[64];
        snprintf(sub, sizeof sub, "Discovered %zu/%d Collectibles", count, TOD_ENDGAME_CODEX_MAX);
        wv_text_rgba(c, f, bx + 32, by + 34, "Holy Grail Codex [X]", 235, 193, 91);
        wv_text_rgba(c, sf, bx + 32, by + 54, sub, 196, 186, 158);
        const size_t rows = TOD_ENDGAME_CODEX_MAX / 2;
        for (size_t col = 0; col < 2; ++col) {
            int32_t cx = bx + 36 + (int32_t)col * 280;
            for (size_t row = 0; row < rows; ++row) {
                size_t idx = col * rows + row;
                const tod_endgame_codex_def *entry = tod_endgame_codex_get((uint8_t)idx);
                bool found = (discovered & (UINT32_C(1) << idx)) != 0;
                char line[96];
                uint8_t rgb[3] = {138, 132, 118};
                snprintf(line, sizeof line, "%s %s", found ? "[OK]" : "[  ]", entry ? entry->name : "");
                if (found)
                    wv_rarity_rgb(TOD_RARITY_UNIQUE, rgb);
                wv_fit_text(sf, line, 268);
                wv_text_rgba(c, sf, cx, by + 84 + (int32_t)row * 22, line, rgb[0], rgb[1], rgb[2]);
            }
        }
    } else {
        wv_text_rgba(c, f, bx + 32, by + 34, "Controls [F1]", 235, 193, 91);
        for (size_t row = 0; row < sizeof help / sizeof help[0]; ++row)
            wv_text_rgba(c, sf, bx + 36, by + 76 + (int32_t)row * 26, help[row], 228, 220, 198);
    }
    tod_canvas_blit_s8(c, bx + 548, by + 438, &wv->ui.btn_cancel_r, false, 255, 255, 255);
}

static int32_t wv_div10_floor(int32_t v)
{
    return v >= 0 ? v / 10 : (v - 9) / 10;
}

static void wv_orig_map_render(const tod_world_view *wv, tod_canvas *c, const tod_game *g, int32_t ox, int32_t oy)
{
    (void)ox;
    (void)oy;
    int32_t mx0 = 2, my0 = 2, mw = 196, mh = 196;
    tod_canvas_fill_rect(c, mx0, my0, mw, mh, 8, 7, 6, 175);
    tod_canvas_frame_rect(c, mx0, my0, mw, mh, 206, 174, 72, 235);

    const tod_game_hero *hero = g->active_hero < TOD_GAME_PARTY ? &g->party[g->active_hero] : NULL;
    int32_t hx = hero ? (int32_t)(hero->x / 65536) : (int32_t)g->cam_x + c->w / 2;
    int32_t hy = hero ? (int32_t)(hero->y / 65536) : (int32_t)g->cam_y + c->h / 2;
    int32_t map_top = my0 + 19;
    int32_t mcx = mx0 + mw / 2, mcy = map_top + (my0 + mh - 1 - map_top) / 2;

    int32_t min_x = mx0 + 2, max_x = mx0 + mw - 3;
    int32_t min_y = map_top + 1, max_y = my0 + mh - 3;

    bool has_map = wv->has_automap && wv->automap.rgba != NULL;
    int32_t map_ox = has_map ? wv->automap.tile_origin_x * TOD_WORLD_MAP_TILE : 0;
    int32_t map_oy = has_map ? wv->automap.tile_origin_y * TOD_WORLD_MAP_TILE : 0;
    int32_t hmx = wv_div10_floor(hx) - map_ox;
    int32_t hmy = wv_div10_floor(hy) - map_oy;

    const uint8_t map_alpha[] = {255, 192, 115};
    uint8_t opacity = map_alpha[wv->automap_opacity < 3 ? wv->automap_opacity : 0];
    if (has_map) {
        for (int32_t sy = my0 + 1; sy < my0 + mh - 1; ++sy) {
            for (int32_t sx = mx0 + 1; sx < mx0 + mw - 1; ++sx) {
                int32_t mx = hmx + (sx - mcx);
                int32_t my = hmy + (sy - mcy);
                if (mx >= 0 && mx < (int32_t)wv->automap.width && my >= 0 && my < (int32_t)wv->automap.height) {
                    const uint8_t *s = wv->automap.rgba + ((size_t)my * (size_t)wv->automap.width + (size_t)mx) * 4u;
                    if (s[3] > 0) {
                        tod_canvas_fill_rect(c, sx, sy, 1, 1, s[0], s[1], s[2], (uint8_t)((unsigned)s[3] * opacity / 255u));
                    }
                }
            }
        }
    } else if (g->level_loaded && g->lex.grid_cell_count > 0) {
        for (size_t i = 0; i < g->lex.grid_cell_count; ++i) {
            const tod_world_lex_cell *cell = &g->lex.grid_cells[i];
            int32_t wx = 128 * ((int32_t)cell->u + (int32_t)cell->v);
            int32_t wy = 64 * ((int32_t)cell->v - (int32_t)cell->u);
            int32_t px = mcx + (wx - hx) / 28;
            int32_t py = mcy + (wy - hy) / 28;
            if (px >= min_x && px + 3 <= max_x && py >= min_y && py + 2 <= max_y) {
                tod_canvas_fill_rect(c, px, py, 4, 3, 132, 112, 82, (uint8_t)(165u * opacity / 255u));
            }
        }
    } else if (g->level_loaded && g->has_walk) {
        for (int32_t wx = hx - 2400; wx <= hx + 2400; wx += 48) {
            for (int32_t wy = hy - 2100; wy <= hy + 2100; wy += 36) {
                if (!tod_game_world_blocked(g, wx, wy)) {
                    int32_t px = mcx + (wx - hx) / 28;
                    int32_t py = mcy + (wy - hy) / 28;
                    if (px >= min_x && px + 1 <= max_x && py >= min_y && py + 1 <= max_y) {
                        tod_canvas_fill_rect(c, px, py, 2, 2, 138, 114, 78, (uint8_t)(170u * opacity / 255u));
                    }
                }
            }
        }
    }

    tod_canvas_fill_rect(c, mx0 + 1, my0 + 1, mw - 2, 18, 8, 7, 6, 180);

    for (size_t i = 0; i < (g->level_loaded ? g->lex.portal_count : 0); ++i) {
        const tod_world_lex_portal *pt = &g->lex.portals[i];
        if (!pt->alt_state && pt->dest_level[0]) {
            int32_t px = has_map ? mcx + (wv_div10_floor(pt->x) - map_ox - hmx) : mcx + (pt->x - hx) / 28;
            int32_t py = has_map ? mcy + (wv_div10_floor(pt->y) - map_oy - hmy) : mcy + (pt->y - hy) / 28;
            if (px - 1 >= min_x && px + 1 <= max_x && py - 1 >= min_y && py + 1 <= max_y) {
                tod_canvas_fill_rect(c, px - 1, py - 1, 3, 3, 238, 196, 84, 245);
            }
        }
    }

    for (size_t i = 0; i < g->actor_count; ++i) {
        const tod_game_actor *a = &g->actors[i];
        if (a->active && a->alive && a->hostile) {
            int32_t wx = (int32_t)(a->x / 65536);
            int32_t wy = (int32_t)(a->y / 65536);
            int32_t px = has_map ? mcx + (wv_div10_floor(wx) - map_ox - hmx) : mcx + (wx - hx) / 28;
            int32_t py = has_map ? mcy + (wv_div10_floor(wy) - map_oy - hmy) : mcy + (wy - hy) / 28;
            if (px - 1 >= min_x && px + 1 <= max_x && py - 1 >= min_y && py + 1 <= max_y) {
                tod_canvas_fill_rect(c, px - 1, py - 1, 3, 3, 224, 58, 58, 245);
            }
        }
    }

    for (int i = 0; i < TOD_GAME_PARTY; ++i) {
        const tod_game_hero *h = &g->party[i];
        if (h->alive) {
            int32_t wx = (int32_t)(h->x / 65536);
            int32_t wy = (int32_t)(h->y / 65536);
            int32_t px = has_map ? mcx + (wv_div10_floor(wx) - map_ox - hmx) : mcx + (wx - hx) / 28;
            int32_t py = has_map ? mcy + (wv_div10_floor(wy) - map_oy - hmy) : mcy + (wy - hy) / 28;
            const tod_s8_image *pin = &wv->ui.automap_team[h == hero ? 1 : 0];
            if (pin->rgba) {
                int32_t tx = px - 3, ty = py - 9;
                for (uint32_t iy = 0; iy < pin->height; ++iy) {
                    int32_t dy = ty + (int32_t)iy;
                    if (dy < map_top || dy >= my0 + mh - 1)
                        continue;
                    for (uint32_t ix = 0; ix < pin->width; ++ix) {
                        int32_t dx = tx + (int32_t)ix;
                        if (dx < mx0 + 1 || dx >= mx0 + mw - 1)
                            continue;
                        const uint8_t *s = pin->rgba + ((size_t)iy * (size_t)pin->width + (size_t)ix) * 4u;
                        if (s[3] > 0)
                            tod_canvas_fill_rect(c, dx, dy, 1, 1, s[0], s[1], s[2], s[3]);
                    }
                }
            } else if (px - 1 >= min_x && px + 1 <= max_x && py - 1 >= min_y && py + 1 <= max_y) {
                if (h == hero) {
                    tod_canvas_fill_rect(c, px - 1, py - 1, 3, 3, 255, 240, 140, 255);
                } else {
                    tod_canvas_fill_rect(c, px - 1, py - 1, 3, 3, 96, 224, 128, 255);
                }
            }
        }
    }

    char buf[128];
    const char *title_src = g->display_name[0] ? g->display_name : g->level_name;
    snprintf(buf, sizeof buf, "%s", title_src);
    wv_fit_text(wv_ui_font(wv), buf, mw - 12);
    wv_text_rgba(c, wv_ui_font(wv), mx0 + 6, my0 + 3, buf, 224, 206, 152);
}

static void wv_orig_hud_tooltip(const tod_world_view *wv, tod_canvas *c, const tod_game *g, int32_t ox, int32_t oy)
{
    bool show_q = wv_show_quest_button(wv);
    int32_t mx = wv->mouse_x, my = wv->mouse_y;
    bool q_tip = show_q && wv_hit_rect(mx, my, ox + 20, oy + 402, (int32_t)wv->ui.btn_quest_notify[0].width, (int32_t)wv->ui.btn_quest_notify[0].height);

    if (!q_tip && wv->mouse_y < oy + 480)
        return;

    const char *title = NULL;
    const char *sub = NULL;

    if (q_tip) {
        title = "Quest Log (Q)";
    } else {
        if (mx >= ox + 19 && mx < ox + 19 + 92 && my >= oy + 492 && my < oy + 492 + 92) {
            title = "Life Orb";
            sub = "Health / Maximum Life";
        } else if (mx >= ox + 688 && mx < ox + 688 + 92 && my >= oy + 492 && my < oy + 492 + 92) {
            title = "Ki Orb";
            sub = "Ki Energy / Power";
        } else if (mx >= ox + 672 && mx < ox + 672 + 44 && my >= oy + 532 && my < oy + 532 + 44) {
            title = "Flame Dart";
            sub = "Fire Spell";
        } else {
            for (int i = 0; i < TOD_GAME_PARTY; ++i) {
                int32_t fx = ox + wv_face_x[i];
                if (mx >= fx && mx < fx + 49 && my >= oy + 528 && my < oy + 528 + 64) {
                    const tod_game_hero *h = &g->party[i];
                    title = h->display_name[0] ? h->display_name : "Hero";
                    sub = h->alive ? "Active Party Member" : "Fallen Hero";
                    break;
                }
            }
        }

        if (!title) {
            if (mx >= ox + 358 && mx < ox + 358 + 41 && my >= oy + 556 && my < oy + 556 + 41) {
                title = "Character Stats (C)";
            } else if (mx >= ox + 403 && mx < ox + 403 + 41 && my >= oy + 556 && my < oy + 556 + 41) {
                title = "Inventory (I)";
            } else if (mx >= ox + 380 && mx < ox + 380 + 41 && my >= oy + 521 && my < oy + 521 + 41) {
                title = "Daimyo / Portals (P)";
            } else if (mx >= ox + 391 && mx < ox + 391 + 19 && my >= oy + 557 && my < oy + 557 + 19) {
                title = "Taskbar";
            } else if (mx >= ox + 465 && mx < ox + 465 + 36 && my >= oy + 538 && my < oy + 538 + 38) {
                title = "Health Potion (H)";
            } else if (mx >= ox + 503 && mx < ox + 503 + 36 && my >= oy + 538 && my < oy + 538 + 38) {
                title = "Ki Potion";
            } else if (mx >= ox + 633 && mx < ox + 633 + 37 && my >= oy + 544 && my < oy + 544 + 37) {
                title = "Switch Weapon (X)";
            } else if (wv->show_taskbar) {
                static const char *const task_titles[5] = {
                    "Controls (F1)", "Tactics", "Spells", "Automap (M)", "Quest"
                };
                for (int k = 0; k < 5; ++k) {
                    int32_t tx = ox + 486 + k * 22;
                    if (mx >= tx && mx < tx + 22 && my >= oy + 579 && my < oy + 579 + 22) {
                        title = task_titles[k];
                        break;
                    }
                }
            }
        }
    }

    if (title) {
        wv_tooltip_box(c, wv_ui_font(wv), wv->mouse_x, q_tip ? (oy + 400) : (oy + 518), title, sub, NULL);
    }
}

static bool wv_contains(const char *s, const char *needle);

static bool wv_cursor_near(int64_t x, int64_t y, int64_t px, int64_t py)
{
    int64_t dx = x - px, dy = y - py;
    return dx >= -36 && dx <= 36 && dy >= -36 && dy <= 36 && dx * dx + dy * dy <= 36 * 36;
}

static void wv_draw_cursor(const tod_world_view *wv, tod_canvas *c, const tod_game *g,
                           int32_t cam_x, int32_t cam_y, int32_t gameplay_h)
{
    if (wv->mouse_x < 0 || wv->mouse_y < 0) return;
    const tod_s8_image *img = &wv->ui.cursor_game;
    int64_t x = (int64_t)cam_x + wv->mouse_x, y = (int64_t)cam_y + wv->mouse_y;
    if (!wv_any_modal(wv) && !wv->show_map && wv->mouse_x < c->w && wv->mouse_y < gameplay_h) {
        bool found = false;
        for (size_t i = 0; i < g->actor_count; ++i) {
            const tod_game_actor *a = &g->actors[i];
            if (!a->active || !a->alive || !wv_cursor_near(x, y, a->x / 65536, a->y / 65536)) continue;
            if (a->hostile) img = &wv->ui.cursor_attack;
            else if (wv_contains(a->id, "Blacksmith") || wv_contains(a->display_name, "Blacksmith")) img = &wv->ui.cursor_hammer;
            else if (wv_contains(a->id, "Daimyo") || wv_contains(a->display_name, "Daimyo") ||
                     wv_contains(a->id, "Shogun") || wv_contains(a->display_name, "Shogun") ||
                     wv_contains(a->id, "Warlord") || wv_contains(a->display_name, "Warlord")) img = &wv->ui.cursor_warlord;
            else img = &wv->ui.cursor_quest;
            found = true;
            break;
        }
        if (!found && g->level_loaded) for (size_t i = 0; i < g->lex.portal_count; ++i) {
            const tod_world_lex_portal *p = &g->lex.portals[i];
            if (!p->alt_state && p->dest_level[0] && wv_cursor_near(x, y, p->x, p->y)) { img = &wv->ui.cursor_tao; found = true; break; }
        }
        if (!found && g->endgame_enabled) for (size_t i = 0; i < g->entrance_count; ++i) {
            const tod_endgame_entrance *e = &g->entrances[i];
            if (e->active && wv_cursor_near(x, y, e->x, e->y)) { img = &wv->ui.cursor_tao; break; }
        }
    }
    if (!img->rgba) img = &wv->ui.cursor_game;
    tod_canvas_blit_s8(c, wv->mouse_x, wv->mouse_y, img, false, 255, 255, 255);
}

static void wv_orig_hud_render(tod_world_view *wv, tod_canvas *c, const tod_game *g)
{
    int32_t ox, oy;
    wv_orig_origin(c->w, c->h, &ox, &oy);
    const tod_font *sf = &wv->font;
    const tod_game_hero *hero = g->active_hero < TOD_GAME_PARTY ? &g->party[g->active_hero] : NULL;

    /* Top selected enemy nameplate using authentic EnemyLifeBar. */
    if (g->selected_actor >= 0 && (size_t)g->selected_actor < g->actor_count) {
        const tod_game_actor *a = &g->actors[g->selected_actor];
        if (a->active) {
            int32_t fx = ox + (800 - 177) / 2, fy = 6;
            tod_canvas_blit_s8(c, fx, fy, &wv->ui.enemy_bar_frame, false, 255, 255, 255);
            if (a->max_hp > 0 && a->hp > 0 && wv->ui.enemy_bar_fill.rgba) {
                int32_t fill_w = (int32_t)((int64_t)118 * (a->hp < a->max_hp ? a->hp : a->max_hp) / a->max_hp);
                wv_blit_s8_clip(c, fx + 24, fy + 4, &wv->ui.enemy_bar_fill,
                                fx + 24 + wv->ui.enemy_bar_fill.offset_x, fy, fill_w, 32);
            }
            wv_text_rgba(c, sf, ox + 400 - tod_font_measure_text(sf, a->display_name, 1) / 2,
                         fy + 33, a->display_name, 238, 212, 148);
        }
    }

    /* Compact bronze badge top-right ONLY in opt-in Endgame mode; keep Base Parity top clear. */
    if (g->endgame_enabled) {
        char tzone[48], badge[160];
        tod_endgame_terror_zone_name(&g->world_ini, g->terror_zone_idx, tzone, sizeof tzone);
        const char *difficulty = tod_difficulty_name(g->difficulty);
        snprintf(badge, sizeof badge, "D%" PRIu32 " %s | Terror:%s | Gold:%" PRId32 " Kills:%" PRIu32,
                 g->dungeon_depth, difficulty ? difficulty : "", tzone, g->gold, g->kills);
        int32_t max_bw = c->w >= 800 ? c->w - 320 : (c->w > 32 ? c->w - 16 : 32);
        wv_fit_text(sf, badge, max_bw);
        int32_t bw = tod_font_measure_text(sf, badge, 1) + 14;
        int32_t bx = c->w - bw - 8, by = 8;
        tod_canvas_fill_rect(c, bx, by, bw, 18, 16, 15, 14, 215);
        tod_canvas_frame_rect(c, bx, by, bw, 18, 128, 102, 58, 235);
        wv_text_rgba(c, sf, bx + 7, by + 4, badge, 235, 208, 142);
        if (g->hardcore_dead) {
            char banner[] = "HARDCORE FALLEN - RECORDED IN LEDGER";
            const uint8_t crimson[3] = {220, 54, 84};
            wv_pill(c, sf, c->w / 2, 46, banner, crimson);
        }
    }

    /* Up to 3 top-left event lines with auto-fade */
    if (g->msg_head != wv->last_msg_head) {
        wv->last_msg_head = g->msg_head;
        wv->last_msg_tick = g->tick;
    }
    if (!wv->show_stats && !wv->show_map && g->msg_head > 0 && g->tick >= wv->last_msg_tick && (g->tick - wv->last_msg_tick) < 150u) {
        uint32_t age = g->tick - wv->last_msg_tick;
        uint8_t alpha = age < 120u ? 255u : (uint8_t)((150u - age) * 255u / 30u);
        for (size_t i = 0; i < 3 && i < g->msg_head; ++i) {
            const char *msg = g->messages[(g->msg_head - 1 - i) % TOD_GAME_MAX_MSGS];
            tod_font_draw_text(c, sf, 12, 8 + (int32_t)i * (sf->glyph_h + 3), msg, 228, 224, 198, alpha, 1, true);
        }
    }

    /* Bottom PlayInterface HUD: side pillar wings if canvas wider than 800, then Background + widgets. */
    if (ox > 0) {
        tod_canvas_fill_rect(c, 0, oy + 480, ox, c->h - (oy + 480), 14, 12, 10, 255);
        tod_canvas_fill_rect(c, ox + 800, oy + 480, c->w - (ox + 800), c->h - (oy + 480), 14, 12, 10, 255);
    }
    bool dark = wv->ui.dark_hud_bg.rgba && (wv_contains_case(g->level_name, "Drk") ||
                wv_contains_case(g->level_name, "Dark") || wv_contains_case(g->level_name, "Meifumado"));
    tod_canvas_blit_s8(c, ox, oy + 480, dark ? &wv->ui.dark_hud_bg : &wv->ui.hud_bg, false, 255, 255, 255);

    float hp_frac = hero && hero->max_hp > 0 && hero->hp > 0 ?
        (float)(hero->hp < hero->max_hp ? hero->hp : hero->max_hp) / hero->max_hp : 0.0f;
    float ki_frac = hero && hero->max_ki > 0 && hero->ki > 0 ?
        (float)(hero->ki < hero->max_ki ? hero->ki : hero->max_ki) / hero->max_ki : 0.0f;
    if (!wv->classic_mode && !wv->fx_disabled && hero) {
        uint64_t now = tod_now_ns();
        if (!wv->orb_smooth_valid || wv->orb_smooth_hero != g->active_hero) {
            wv->smooth_hp_frac = hp_frac;
            wv->smooth_ki_frac = ki_frac;
        } else {
            float dt = now >= wv->orb_smooth_ns ? (float)(now - wv->orb_smooth_ns) * 1e-9f : 0.0f;
            if (dt > 0.1f) dt = 0.1f;
            float factor = 1.0f - expf(-dt * 10.0f);
            wv->smooth_hp_frac += (hp_frac - wv->smooth_hp_frac) * factor;
            wv->smooth_ki_frac += (ki_frac - wv->smooth_ki_frac) * factor;
            if (fabsf(hp_frac - wv->smooth_hp_frac) < 0.001f) wv->smooth_hp_frac = hp_frac;
            if (fabsf(ki_frac - wv->smooth_ki_frac) < 0.001f) wv->smooth_ki_frac = ki_frac;
        }
        wv->orb_smooth_ns = now;
        wv->orb_smooth_hero = g->active_hero;
        wv->orb_smooth_valid = true;
        hp_frac = wv->smooth_hp_frac;
        ki_frac = wv->smooth_ki_frac;
    } else wv->orb_smooth_valid = false;

    /* Left Life Orb + Rings + Tactic Circle */

    uint16_t orb_f = (uint16_t)((g->tick / 4u) % 4u);
    const tod_s8_image *life = dark && wv->ui.dark_life_orb[orb_f].rgba ? &wv->ui.dark_life_orb[orb_f] : &wv->ui.life_orb[orb_f];
    const tod_s8_image *mana = dark && wv->ui.dark_mana_orb[orb_f].rgba ? &wv->ui.dark_mana_orb[orb_f] : &wv->ui.mana_orb[orb_f];
    if (hero && hp_frac > 0.0f && life->rgba) {
        int32_t oh_full = life->height > 0 ? (int32_t)life->height : 88;
        int32_t frac = (int32_t)(oh_full * hp_frac);
        int32_t top_y = oy + 488 + (int32_t)life->offset_y + oh_full - frac;
        wv_blit_s8_clip(c, ox + 19, oy + 488, life,
                        ox + 19 + (int32_t)life->offset_x, top_y,
                        (int32_t)life->width + 2, frac + 1);
    }
    tod_canvas_blit_s8(c, ox + 17, oy + 492, &wv->ui.life_rings, false, 255, 255, 255);
    tod_canvas_blit_s8(c, ox + 57, oy + 539,
                       wv->ui.tactic_blank.rgba ? &wv->ui.tactic_blank : &wv->ui.play_btn,
                       false, 255, 255, 255);
    wv_text_rgba(c, sf, ox + 56, oy + 575, wv_stance_name(g), 235, 208, 142);

    /* Right Ki Orb + Rings + Active Spell Circle */
    if (hero && ki_frac > 0.0f && mana->rgba) {
        int32_t oh_full = mana->height > 0 ? (int32_t)mana->height : 88;
        int32_t frac = (int32_t)(oh_full * ki_frac);
        int32_t top_y = oy + 488 + (int32_t)mana->offset_y + oh_full - frac;
        wv_blit_s8_clip(c, ox + 688, oy + 488, mana,
                        ox + 688 + (int32_t)mana->offset_x, top_y,
                        (int32_t)mana->width + 2, frac + 1);
    }
    tod_canvas_blit_s8(c, ox + 686, oy + 492, &wv->ui.mana_rings, false, 255, 255, 255);
    const tod_s8_image *spell = hero && hero->selected_spell < TOD_SPELL_COUNT &&
        wv->ui.spell_btns[hero->selected_spell].rgba ? &wv->ui.spell_btns[hero->selected_spell] : &wv->ui.spell_btn;
    tod_canvas_blit_s8(c, ox + 676, oy + 536, spell, false, 255, 255, 255);

    /* 4 Samurai Portraits + Top/Bottom mini HP/Ki bars + Color Selection Frame */
    for (int i = 0; i < TOD_GAME_PARTY; ++i) {
        const tod_game_hero *h = &g->party[i];
        int32_t fx = ox + wv_face_x[i], fy = oy + 531;
        size_t cls = wv_hero_head_idx(h->id);
        tod_canvas_blit_s8(c, fx, fy, &wv->ui.heads[cls][h->alive ? 0 : 1], false, 255, 255, 255);
        if (h->max_hp > 0 && h->hp > 0 && wv->ui.mini_hp.rgba) {
            int32_t w = (int32_t)((int64_t)45 * (h->hp < h->max_hp ? h->hp : h->max_hp) / h->max_hp);
            wv_blit_s8_clip(c, fx + 2, fy - 1, &wv->ui.mini_hp, fx + 2, fy - 1, w, 6);
        }
        if (h->max_ki > 0 && h->ki > 0 && wv->ui.mini_ki.rgba) {
            int32_t w = (int32_t)((int64_t)45 * (h->ki < h->max_ki ? h->ki : h->max_ki) / h->max_ki);
            wv_blit_s8_clip(c, fx + 2, fy + 55, &wv->ui.mini_ki, fx + 2, fy + 55, w, 6);
        }
        if (g->coop_players > 1 && i < g->coop_players) {
            tod_canvas_blit_s8(c, fx, fy, &wv->ui.hilite[i], false, 255, 255, 255);
            char ptag[8];
            uint8_t crgb[3];
            wv_coop_rgb((size_t)i, crgb);
            snprintf(ptag, sizeof ptag, "P%d", i + 1);
            wv_text_rgba(c, sf, fx + 3, fy + 4, ptag, crgb[0], crgb[1], crgb[2]);
        } else if (h == hero) {
            tod_canvas_blit_s8(c, fx, fy, &wv->ui.hilite[0], false, 255, 255, 255);
        }
    }

    /* Center Medallions & Switch Weapon */
    tod_canvas_blit_s8(c, ox + 380, oy + 521, &wv->ui.btn_daimyo[0], false, 255, 255, 255);
    tod_canvas_blit_s8(c, ox + 358, oy + 556, &wv->ui.btn_stats[wv->show_stats ? 1 : 0], false, 255, 255, 255);
    tod_canvas_blit_s8(c, ox + 403, oy + 556, &wv->ui.btn_inv[wv->show_inv ? 1 : 0], false, 255, 255, 255);
    tod_canvas_blit_s8(c, ox + 391, oy + 557, &wv->ui.btn_taskbar[wv->show_taskbar ? 1 : 0], false, 255, 255, 255);
    tod_canvas_blit_s8(c, ox + 633, oy + 544, &wv->ui.btn_switch_wpn[0], false, 255, 255, 255);

    /* Belt Potion Slots (Slot 1 = HP Potion, Slot 2 = Ki Potion) */
    if (g->health_potions > 0 && wv->ui.pot_hp.rgba) {
        wv_blit_fit_rgba(c, ox + 465, oy + 539, 36, 36, &wv->ui.pot_hp);
        if (g->health_potions > 1) {
            char pcnt[16];
            snprintf(pcnt, sizeof pcnt, "%" PRId32, g->health_potions);
            wv_text_rgba(c, sf, ox + 467, oy + 539, pcnt, 255, 226, 178);
        }
    }
    if (g->ki_potions > 0 && wv->ui.pot_ki.rgba) {
        wv_blit_fit_rgba(c, ox + 503, oy + 539, 36, 36, &wv->ui.pot_ki);
        if (g->ki_potions > 1) {
            char pcnt[16];
            snprintf(pcnt, sizeof pcnt, "%" PRId32, g->ki_potions);
            wv_text_rgba(c, sf, ox + 505, oy + 539, pcnt, 178, 214, 255);
        }
    }

    /* Expandable Bottom Taskbar */
    if (wv->show_taskbar) {
        tod_canvas_blit_s8(c, ox + 482, oy + 577, &wv->ui.task_frame, false, 255, 255, 255);
        for (int k = 0; k < 5; ++k)
            tod_canvas_blit_s8(c, ox + 486 + k * 22, oy + 579, &wv->ui.task_icons[k], false, 255, 255, 255);
    }

    if (wv->show_map) {
        wv_orig_map_render(wv, c, g, ox, oy);
        if (g->msg_head > 0 && g->tick >= wv->last_msg_tick && g->tick - wv->last_msg_tick < 150u) {
            const char *msg = g->messages[(g->msg_head - 1) % TOD_GAME_MAX_MSGS];
            if (strncmp(msg, "Automap Opacity:", 16) == 0)
                wv_text_rgba(c, sf, 12, 8, msg, 228, 224, 198);
        }
    }

    if (wv->show_options) {
        wv_options_render(wv, c);
    } else if (wv_any_modal(wv)) {
        if (wv_orig_modal_ready(wv, c->w, c->h)) {
            wv_orig_modal_render(wv, c, g);
        } else {
            tod_canvas modal_area = *c;
            modal_area.h = c->h > 120 ? c->h - 120 : c->h;
            wv_modal(wv, &modal_area, g);
        }
    } else {
        wv_prompt_strip(wv, c, g, oy + 480);
    }

    if (wv_show_quest_button(wv)) {
        bool q_hov = wv_hit_rect(wv->mouse_x, wv->mouse_y, ox + 20, oy + 402,
                                 (int32_t)wv->ui.btn_quest_notify[0].width,
                                 (int32_t)wv->ui.btn_quest_notify[0].height);
        tod_canvas_blit_s8(c, ox + 20, oy + 402,
                           &wv->ui.btn_quest_notify[q_hov && wv->ui.btn_quest_notify[1].rgba ? 1 : 0],
                           false, 255, 255, 255);
    }

    if (!wv->show_options)
        wv_orig_hud_tooltip(wv, c, g, ox, oy);

}

static bool wv_contains(const char *s, const char *needle)
{
    for (; *s; ++s) {
        const char *a = s, *b = needle;
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { ++a; ++b; }
        if (!*b) return true;
    }
    return false;
}

static int wv_zone(const char *s)
{
    if (wv_contains(s, "cave") || wv_contains(s, "crypt") || wv_contains(s, "mine") || wv_contains(s, "dungeon")) return 1;
    if (wv_contains(s, "dark") || wv_contains(s, "nether") || wv_contains(s, "throne")) return 2;
    if (wv_contains(s, "wilder") || wv_contains(s, "outside") || wv_contains(s, "village") || wv_contains(s, "forest") || wv_contains(s, "mountain")) return 3;
    return 0;
}

static void wv_add_light(uint16_t *grid, int32_t grid_w, int32_t grid_h, int32_t gw, int32_t gh,
                         int32_t lx, int32_t ly, int32_t rx, int32_t ry,
                         int32_t lr, int32_t lg, int32_t lb, uint32_t flick_pct)
{
    static const uint8_t roots[256] = {
        0, 16, 22, 27, 32, 35, 39, 42, 45, 48, 50, 53, 55, 57, 59, 61,
        64, 65, 67, 69, 71, 73, 75, 76, 78, 80, 81, 83, 84, 86, 87, 89,
        90, 91, 93, 94, 96, 97, 98, 99, 101, 102, 103, 104, 106, 107, 108, 109,
        110, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126,
        128, 128, 129, 130, 131, 132, 133, 134, 135, 136, 137, 138, 139, 140, 141, 142,
        143, 144, 144, 145, 146, 147, 148, 149, 150, 150, 151, 152, 153, 154, 155, 155,
        156, 157, 158, 159, 160, 160, 161, 162, 163, 163, 164, 165, 166, 167, 167, 168,
        169, 170, 170, 171, 172, 173, 173, 174, 175, 176, 176, 177, 178, 178, 179, 180,
        181, 181, 182, 183, 183, 184, 185, 185, 186, 187, 187, 188, 189, 189, 190, 191,
        192, 192, 193, 193, 194, 195, 195, 196, 197, 197, 198, 199, 199, 200, 201, 201,
        202, 203, 203, 204, 204, 205, 206, 206, 207, 208, 208, 209, 209, 210, 211, 211,
        212, 212, 213, 214, 214, 215, 215, 216, 217, 217, 218, 218, 219, 219, 220, 221,
        221, 222, 222, 223, 224, 224, 225, 225, 226, 226, 227, 227, 228, 229, 229, 230,
        230, 231, 231, 232, 232, 233, 234, 234, 235, 235, 236, 236, 237, 237, 238, 238,
        239, 240, 240, 241, 241, 242, 242, 243, 243, 244, 244, 245, 245, 246, 246, 247,
        247, 248, 248, 249, 249, 250, 250, 251, 251, 252, 252, 253, 253, 254, 254, 255,
    };
    if (lx + rx < 0 || lx - rx > gw || ly + ry < 0 || ly - ry > gh) return;
    int32_t gx0 = (lx - rx) / 16; if (gx0 < 0) gx0 = 0;
    int32_t gx1 = (lx + rx + 15) / 16; if (gx1 >= grid_w) gx1 = grid_w - 1;
    int32_t gy0 = (ly - ry) / 16; if (gy0 < 0) gy0 = 0;
    int32_t gy1 = (ly + ry + 15) / 16; if (gy1 >= grid_h) gy1 = grid_h - 1;
    for (int32_t y = gy0; y <= gy1; ++y) for (int32_t x = gx0; x <= gx1; ++x) {
        int64_t u = ((int64_t)x * 16 - lx) * 256 / rx, v = ((int64_t)y * 16 - ly) * 256 / ry;
        uint64_t d2 = (uint64_t)(u*u + v*v);
        if (d2 >= 65536) continue;
        uint32_t root = roots[d2 >> 8];
        while ((root + 1u) * (root + 1u) <= d2) ++root;
        uint32_t t = 256u - root, w = ((t*t >> 8) * flick_pct) / 100u;
        uint16_t *c = grid + ((size_t)y * (size_t)grid_w + (size_t)x) * 3u;
        int32_t col[3] = {lr, lg, lb};
        for (int k = 0; k < 3; ++k) { uint32_t n = c[k] + ((uint32_t)col[k] * w >> 8); c[k] = (uint16_t)(n > 285 ? 285 : n); }
    }
}

static void wv_status_light(uint16_t *grid, int32_t grid_w, int32_t grid_h, int32_t gw, int32_t gh,
                            int32_t x, int32_t y, const tod_status_effects *s)
{
    if (s->burn_ticks) wv_add_light(grid,grid_w,grid_h,gw,gh,x,y,145,108,200,95,25,100);
    if (s->shield_ticks) wv_add_light(grid,grid_w,grid_h,gw,gh,x,y,145,108,60,175,200,100);
    if (s->reflect_ticks) wv_add_light(grid,grid_w,grid_h,gw,gh,x,y,145,108,200,165,55,100);
}

static uint32_t wv_vfx_rand(tod_world_view *wv)
{
    wv->vfx_rng = wv->vfx_rng * 1664525u + 1013904223u;
    return wv->vfx_rng;
}

static void wv_spawn(tod_world_view *wv, float x, float y, uint8_t r, uint8_t g, uint8_t b, uint8_t size, uint8_t life, float vy)
{
    for (size_t i = 0; i < TOD_WV_MAX_PARTICLES; ++i) if (!wv->particles[i].life) {
        tod_wv_particle *p = &wv->particles[i];
        p->x = x + (float)((int)(wv_vfx_rand(wv) % 13u) - 6); p->y = y;
        p->vx = (float)((int)(wv_vfx_rand(wv) % 9u) - 4) * 0.12f;
        p->vy = vy; p->r = r; p->g = g; p->b = b; p->size = size; p->life = p->max_life = life;
        break;
    }
}

static void wv_status_fx(tod_world_view *wv, int64_t x, int64_t y, const tod_status_effects *s, tod_actor_anim anim, uint64_t tick)
{
    float fx = (float)(x / 65536), fy = (float)(y / 65536) - 20.0f;
    if (!(tick & 1u)) {
        if (s->burn_ticks) wv_spawn(wv,fx,fy,220,85,20,3,18,-0.8f);
        if (s->freeze_ticks) wv_spawn(wv,fx,fy,85,180,220,3,20,0.5f);
        if (s->shield_ticks) wv_spawn(wv,fx,fy,60,180,190,3,18,-0.3f);
    }
    if (anim == TOD_ANIM_HIT) wv_spawn(wv,fx,fy,255,190,90,3,8,-0.6f);
}

static void wv_update_fx(tod_world_view *wv, const tod_game *g, int32_t cam_x, int32_t cam_y, int32_t width, int32_t height)
{
    if (wv->fx_disabled || wv->classic_mode) return;
    if (wv->vfx_last_transitions != g->transitions) {
        memset(wv->particles, 0, sizeof wv->particles);
        wv->vfx_last_transitions = g->transitions; wv->vfx_last_tick = UINT64_MAX;
    }
    if (wv->vfx_last_tick == g->tick) return;
    uint64_t dt = (g->tick > wv->vfx_last_tick) ? (g->tick - wv->vfx_last_tick) : 0;
    if (g->tick < wv->vfx_last_tick || dt > 60) {
        memset(wv->particles, 0, sizeof wv->particles);
        dt = 1;
    }
    wv->vfx_last_tick = g->tick;
    for (size_t i = 0; i < TOD_WV_MAX_PARTICLES; ++i) {
        tod_wv_particle *p = &wv->particles[i];
        if (!p->life) continue;
        if (p->life <= (uint8_t)dt) p->life = 0;
        else {
            p->x += p->vx * (float)dt;
            p->y += p->vy * (float)dt;
            p->life = (uint8_t)(p->life - (uint8_t)dt);
        }
    }
    static const uint8_t colors[6][3] = {{230,140,50},{255,110,25},{90,200,255},{200,150,60},{135,180,255},{175,65,220}};
    for (size_t i = 0; i < TOD_GAME_MAX_PROJ; ++i) {
        const tod_game_proj *p = &g->projs[i];
        if (!p->active || p->element == TOD_ELEM_PHYSICAL || p->element >= TOD_ELEM_COUNT) continue;
        const uint8_t *c = colors[p->element];
        int count = 3;
        for (int n = 0; n < count; ++n)
            wv_spawn(wv,(float)(p->x/65536),(float)(p->y/65536),c[0],c[1],c[2],4,18,p->element == TOD_ELEM_WATER ? 0.5f : -0.5f);
    }
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) if (g->party[i].alive)
        wv_status_fx(wv,g->party[i].x,g->party[i].y,&g->party[i].status,g->party[i].anim,g->tick);
    for (size_t i = 0; i < g->actor_count; ++i) if (g->actors[i].active && g->actors[i].alive)
        wv_status_fx(wv,g->actors[i].x,g->actors[i].y,&g->actors[i].status,g->actors[i].anim,g->tick);
if ((g->tick % 4u) == 0) {
    unsigned visible = 0;
    for (size_t i = 0; i < g->lex.light_count && visible < 16; ++i) {
        const tod_world_lex_light *lt = &g->lex.lights[i];
        if (lt->alt_state || lt->x < cam_x || lt->y < cam_y ||
            (int64_t)lt->x >= (int64_t)cam_x + width ||
            (int64_t)lt->y >= (int64_t)cam_y + height) continue;
        ++visible;
        wv_spawn(wv, (float)lt->x, (float)lt->y - 8.0f, 255, 158, 42, 3, 22, -0.75f);
    }
}
    /* Ambient particles have size 2, which also provides a cheap population cap. */
    size_t ambient = 0;
    for (size_t i = 0; i < TOD_WV_MAX_PARTICLES; ++i) if (wv->particles[i].life && wv->particles[i].size == 2) ++ambient;
    int zone = wv_zone(g->level_name);
    if (ambient < 68 && width > 0 && height > 0) {
        static const uint8_t c[4][3] = {{220,175,85},{90,210,255},{255,95,65},{235,210,110}};
        int32_t x = cam_x + (int32_t)(wv_vfx_rand(wv) % (uint32_t)width);
        int32_t y = cam_y + (int32_t)(wv_vfx_rand(wv) % (uint32_t)height);
        wv_spawn(wv,(float)x,(float)y,c[zone][0],c[zone][1],c[zone][2],2,40,-0.15f);
    }
}

static void wv_add_pixel(tod_canvas *c, int32_t x, int32_t y, uint8_t r, uint8_t g, uint8_t b, unsigned shift)
{
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return;
    uint8_t *p = c->rgba + (size_t)y * c->stride + (size_t)x * 4u;
    unsigned v[3] = {r >> shift, g >> shift, b >> shift};
    for (int k = 0; k < 3; ++k) { unsigned n = p[k] + v[k]; p[k] = (uint8_t)(n > 255 ? 255 : n); }
}

static void wv_draw_halo(tod_canvas *c, int32_t cx, int32_t cy, int32_t radius,
                         uint8_t r, uint8_t g, uint8_t b, uint8_t intensity)
{
    if (radius < 8) radius = 8;
    if (radius > 96) radius = 96;
    if ((int64_t)cx + radius < 0 || (int64_t)cy + radius < 0 ||
        (int64_t)cx - radius >= c->w || (int64_t)cy - radius >= c->h) return;
    int32_t x0 = cx - radius < 0 ? 0 : cx - radius;
    int32_t y0 = cy - radius < 0 ? 0 : cy - radius;
    int32_t x1 = cx + radius >= c->w ? c->w - 1 : cx + radius;
    int32_t y1 = cy + radius >= c->h ? c->h - 1 : cy + radius;
    int32_t rr = radius * radius;
    uint8_t increments[97][4];
    const uint8_t col[3] = {r, g, b};
    for (int d = 0; d < radius; ++d) {
        unsigned t = (unsigned)((radius - d) * 255 / radius);
        unsigned a = ((t * t / 255u) * t / 255u) * intensity / 255u;
        for (int k = 0; k < 3; ++k) increments[d][k] = (uint8_t)(col[k] * a / 255u);
        increments[d][3] = 0;
    }
    for (int32_t y = y0; y <= y1; ++y) {
        int32_t dy = y - cy, remaining = rr - dy * dy;
        if (remaining <= 0) continue;
        int32_t span = (int32_t)sqrt((double)(remaining - 1));
        int32_t left = cx - span > x0 ? cx - span : x0;
        int32_t right = cx + span < x1 ? cx + span : x1;
        int32_t x = left, distance = radius - 1;
        for (; x <= right;) {
            uint8_t add[16];
            int count = right - x + 1 < 4 ? right - x + 1 : 4;
            for (int j = 0; j < count; ++j) {
                int32_t dx = x + j - cx, d2 = dx * dx + dy * dy;
                while (distance * distance > d2) --distance;
                while ((distance + 1) * (distance + 1) <= d2) ++distance;
                memcpy(add + j * 4, increments[distance], 4);
            }
            uint8_t *px = c->rgba + (size_t)y * c->stride + (size_t)x * 4u;
#if (defined(__ARM_NEON) || defined(__aarch64__)) && !defined(__BIG_ENDIAN__)
            if (count == 4) {
                vst1q_u8(px, vqaddq_u8(vld1q_u8(px), vld1q_u8(add)));
            } else
#elif defined(__SSE2__)
            if (count == 4) {
                __m128i pixels = _mm_loadu_si128((const __m128i *)(const void *)px);
                __m128i delta = _mm_loadu_si128((const __m128i *)(const void *)add);
                _mm_storeu_si128((__m128i *)(void *)px, _mm_adds_epu8(pixels, delta));
            } else
#endif
            for (int j = 0; j < count * 4; ++j) {
                unsigned v = px[j] + add[j];
                px[j] = (uint8_t)(v > 255u ? 255u : v);
            }
            x += count;
        }
    }
}

static void wv_draw_fx(tod_world_view *wv, tod_canvas *c, const tod_game *g, int32_t cam_x, int32_t cam_y)
{
    if (wv->fx_disabled || wv->classic_mode) return;
    int zone = wv_zone(g->level_name);
    for (size_t i = 0; i < g->lex.light_count; ++i) {
        const tod_world_lex_light *lt = &g->lex.lights[i];
        if (lt->alt_state) continue;
        uint8_t r = (uint8_t)lt->rgba, green = (uint8_t)(lt->rgba >> 8), b = (uint8_t)(lt->rgba >> 16);
        if (!(r | green | b)) continue;
        if (r == 255 && green == 255 && b == 255) {
            r = 255; green = zone == 2 ? 108 : 178; b = zone == 2 ? 38 : 72;
        }
        int32_t radius = (int32_t)lt->radius / 3 + 38;
        if (radius < 42) radius = 42;
        if (radius > 76) radius = 76;
        unsigned phase = (unsigned)((g->tick / 4u + i * 5u) % 8u);
        if (phase > 4) phase = 8 - phase;
        wv_draw_halo(c, lt->x - cam_x, lt->y - cam_y, radius, r, green, b, (uint8_t)(70u + phase * 3u));
    }
    static const uint8_t colors[6][3] = {{245,165,65},{255,125,22},{52,218,255},{235,178,52},{115,198,255},{228,58,255}};
    for (size_t i = 0; i < TOD_GAME_MAX_PROJ; ++i) {
        const tod_game_proj *p = &g->projs[i];
        if (!p->active || p->element == TOD_ELEM_PHYSICAL || p->element >= TOD_ELEM_COUNT) continue;
        const uint8_t *col = colors[p->element];
        wv_draw_halo(c, (int32_t)(p->x / 65536) - cam_x, (int32_t)(p->y / 65536) - cam_y,
                     42 + (int32_t)p->element * 3, col[0], col[1], col[2], 138);
    }
    for (size_t i = 0; i < TOD_WV_MAX_PARTICLES; ++i) {
        const tod_wv_particle *p = &wv->particles[i]; if (!p->life || !p->max_life) continue;
        int32_t x = (int32_t)p->x - cam_x, y = (int32_t)p->y - cam_y;
        int radius = p->size >= 4 ? 4 : p->size >= 3 ? 3 : 2;
        int r2 = radius * radius;
        unsigned life_a = (unsigned)p->life * 255u / p->max_life;
        int64_t left = (int64_t)x - radius, right = (int64_t)x + radius;
        int64_t top = (int64_t)y - radius, bottom = (int64_t)y + radius;
        if (right < 0 || bottom < 0 || left >= c->w || top >= c->h) continue;
        int dy0 = top < 0 ? -y : -radius, dy1 = bottom >= c->h ? c->h - 1 - y : radius;
        int dx0 = left < 0 ? -x : -radius, dx1 = right >= c->w ? c->w - 1 - x : radius;
        for (int dy = dy0; dy <= dy1; ++dy) for (int dx = dx0; dx <= dx1; ++dx) {
            int d2 = dx * dx + dy * dy;
            if (d2 > r2) continue;
            unsigned a = life_a * (unsigned)(r2 - d2 + 1) / (unsigned)(r2 + 1);
            unsigned hot = p->size >= 3 && d2 == 0 ? 96u : 0u;
            uint8_t r = (uint8_t)((p->r + (255u - p->r) * hot / 255u) * a / 255u);
            uint8_t green = (uint8_t)((p->g + (255u - p->g) * hot / 255u) * a / 255u);
            uint8_t b = (uint8_t)((p->b + (255u - p->b) * hot / 255u) * a / 255u);
            uint8_t *px = c->rgba + (size_t)(y + dy) * c->stride + (size_t)(x + dx) * 4u;
            const uint8_t col[3] = {r, green, b};
            for (int k = 0; k < 3; ++k) {
                unsigned v = px[k] + col[k];
                px[k] = (uint8_t)(v > 255u ? 255u : v);
            }
        }
    }
}

static void wv_contact_shadow(tod_canvas *c, int32_t x, int32_t y)
{
    static const uint8_t widths[11] = {3,7,10,11,12,13,12,11,10,7,3};
    for (int i = 0; i < 11; ++i) {
        int w = widths[i];
        int64_t yy = (int64_t)y + i - 4, left = (int64_t)x - w, right = (int64_t)x + w;
        if (yy < 0 || yy >= c->h || right < 0 || left >= c->w) continue;
        if (left < 0) left = 0;
        if (right >= c->w) right = c->w - 1;
        uint8_t *px = c->rgba + (size_t)yy * c->stride + (size_t)left * 4u;
        for (int64_t xx = left; xx <= right; ++xx, px += 4) {
            int passes = w > 3 && xx >= (int64_t)x - w + 3 && xx <= (int64_t)x + w - 3 ? 2 : 1;
            for (int pass = 0; pass < passes; ++pass) {
                unsigned alpha = pass ? 96u : 72u, inv = 255u - alpha;
                if (px[3] == 255u) {
                    for (int k = 0; k < 3; ++k) px[k] = (uint8_t)(((px[k] * inv + 128u) * 257u) >> 16);
                } else {
                    unsigned weight = px[3] * inv, total = alpha * 255u + weight;
                    for (int k = 0; k < 3; ++k) px[k] = (uint8_t)((px[k] * weight + total / 2u) / total);
                    px[3] = (uint8_t)(((total + 128u) * 257u) >> 16);
                }
            }
        }
    }
}

static void wv_apply_lighting_rows(tod_canvas *world, const uint16_t *grid, int32_t grid_w, int32_t y0, int32_t y1, const uint8_t (*tone_lut)[256])
{
    int32_t gw = world->w;
    for (int32_t y = y0; y < y1; ++y) {
        int32_t gy = y >> 4;
        uint32_t fy = (uint32_t)(y & 15), ify = 16u - fy;
        uint8_t *row = world->rgba + (size_t)y * world->stride;
        const uint16_t *g0 = grid + (size_t)gy * (size_t)grid_w * 3u;
        const uint16_t *g1 = g0 + (size_t)grid_w * 3u;
        for (int32_t gx = 0; gx < grid_w - 1; ++gx) {
            int32_t x = gx * 16, end = x + 16 < gw ? x + 16 : gw;
            const uint16_t *c00 = g0 + (size_t)gx * 3u;
            const uint16_t *c10 = c00 + 3;
            const uint16_t *c01 = g1 + (size_t)gx * 3u;
            const uint16_t *c11 = c01 + 3;
            int32_t l0[3], l1[3], cur[3], step[3];
            for (int k = 0; k < 3; ++k) {
                l0[k] = (int32_t)(c00[k] * ify + c01[k] * fy);
                l1[k] = (int32_t)(c10[k] * ify + c11[k] * fy);
                cur[k] = l0[k] << 4; step[k] = l1[k] - l0[k];
            }
#if (defined(__ARM_NEON) || defined(__aarch64__)) && !defined(__BIG_ENDIAN__)
            if (end - x == 16) {
                for (int chunk = 0; chunk < 2; ++chunk) {
                    const int32x4_t ramp0 = {0, 1, 2, 3}, ramp1 = {4, 5, 6, 7};
                    uint8_t *px = row + (size_t)x * 4u;
                    uint8x8x4_t rgba = vld4_u8(px);
                    for (int k = 0; k < 3; ++k) {
                        uint16x8_t pixels = vmovl_u8(rgba.val[k]);
                        int32x4_t v0 = vmlaq_s32(vdupq_n_s32(cur[k]), ramp0, vdupq_n_s32(step[k]));
                        int32x4_t v1 = vmlaq_s32(vdupq_n_s32(cur[k]), ramp1, vdupq_n_s32(step[k]));
                        uint16x8_t factor = vcombine_u16(vshrn_n_u32(vreinterpretq_u32_s32(v0), 8),
                                                          vshrn_n_u32(vreinterpretq_u32_s32(v1), 8));
                        if (l0[k] <= 255 * 16 && l1[k] <= 255 * 16) {
                            rgba.val[k] = vshrn_n_u16(vmulq_u16(pixels, factor), 8);
                        } else {
                            uint16x4_t lo = vshrn_n_u32(vmull_u16(vget_low_u16(pixels), vget_low_u16(factor)), 8);
                            uint16x4_t hi = vshrn_n_u32(vmull_u16(vget_high_u16(pixels), vget_high_u16(factor)), 8);
                            rgba.val[k] = vqmovn_u16(vcombine_u16(lo, hi));
                        }
                        cur[k] += 8 * step[k];
                    }
                    vst4_u8(px, rgba);
                    if (tone_lut) for (int j = 0; j < 8; ++j)
                        for (int k = 0; k < 3; ++k) px[j * 4 + k] = tone_lut[k][px[j * 4 + k]];
                    x += 8;
                }
            }
#elif defined(__SSE2__)
            for (; end - x >= 4; x += 4) {
                uint8_t *px = row + (size_t)x * 4u;
                uint16_t factors[16];
                for (int j = 0; j < 4; ++j) {
                    for (int k = 0; k < 3; ++k) factors[j * 4 + k] = (uint16_t)((cur[k] + j * step[k]) >> 8);
                    factors[j * 4 + 3] = 256;
                }
                __m128i pixels = _mm_loadu_si128((const __m128i *)(const void *)px);
                __m128i zero = _mm_setzero_si128();
                __m128i p0 = _mm_unpacklo_epi8(pixels, zero), p1 = _mm_unpackhi_epi8(pixels, zero);
                __m128i f0 = _mm_loadu_si128((const __m128i *)(const void *)factors);
                __m128i f1 = _mm_loadu_si128((const __m128i *)(const void *)(factors + 8));
                __m128i lo0 = _mm_mullo_epi16(p0, f0), hi0 = _mm_mulhi_epu16(p0, f0);
                __m128i lo1 = _mm_mullo_epi16(p1, f1), hi1 = _mm_mulhi_epu16(p1, f1);
                __m128i a = _mm_packs_epi32(_mm_srli_epi32(_mm_unpacklo_epi16(lo0, hi0), 8),
                                             _mm_srli_epi32(_mm_unpackhi_epi16(lo0, hi0), 8));
                __m128i b = _mm_packs_epi32(_mm_srli_epi32(_mm_unpacklo_epi16(lo1, hi1), 8),
                                             _mm_srli_epi32(_mm_unpackhi_epi16(lo1, hi1), 8));
                _mm_storeu_si128((__m128i *)(void *)px, _mm_packus_epi16(a, b));
                if (tone_lut) for (int j = 0; j < 4; ++j)
                    for (int k = 0; k < 3; ++k) px[j * 4 + k] = tone_lut[k][px[j * 4 + k]];
                for (int k = 0; k < 3; ++k) cur[k] += 4 * step[k];
            }
#endif
            for (; x < end; ++x) {
            uint8_t *px = row + (size_t)x * 4u;
            uint32_t mr = (uint32_t)(cur[0] >> 8), mg = (uint32_t)(cur[1] >> 8), mb = (uint32_t)(cur[2] >> 8);
            uint32_t nr = ((uint32_t)px[0] * mr) >> 8; px[0] = nr > 255u ? 255u : (uint8_t)nr;
            uint32_t ng = ((uint32_t)px[1] * mg) >> 8; px[1] = ng > 255u ? 255u : (uint8_t)ng;
            uint32_t nb = ((uint32_t)px[2] * mb) >> 8; px[2] = nb > 255u ? 255u : (uint8_t)nb;
            if (tone_lut) for (int k = 0; k < 3; ++k) px[k] = tone_lut[k][px[k]];
            cur[0] += step[0]; cur[1] += step[1]; cur[2] += step[2];
            }
        }
    }
}

#if defined(TOD_HAVE_PTHREAD)
typedef struct wv_light_pool wv_light_pool;
typedef struct { wv_light_pool *pool; int index; } wv_light_worker;
struct wv_light_pool {
    pthread_mutex_t mutex;
    pthread_cond_t job, finished;
    pthread_t threads[3];
    wv_light_worker workers[3];
    unsigned generation, done;
    bool stop;
    tod_canvas *world;
    const uint16_t *grid;
    const uint8_t (*tone_lut)[256];
    int32_t grid_w;
};

static void *wv_light_worker_main(void *arg)
{
    wv_light_worker *worker = arg;
    wv_light_pool *pool = worker->pool;
    unsigned seen = 0;
    pthread_mutex_lock(&pool->mutex);
    for (;;) {
        while (!pool->stop && seen == pool->generation)
            pthread_cond_wait(&pool->job, &pool->mutex);
        if (pool->stop) break;
        seen = pool->generation;
        tod_canvas *world = pool->world;
        const uint16_t *grid = pool->grid;
        int32_t grid_w = pool->grid_w;
        const uint8_t (*tone_lut)[256] = pool->tone_lut;
        int32_t y0 = (int32_t)((int64_t)world->h * worker->index / 4) & ~15;
        int32_t y1 = worker->index == 3 ? world->h :
                     (int32_t)((int64_t)world->h * (worker->index + 1) / 4) & ~15;
        pthread_mutex_unlock(&pool->mutex);
        wv_apply_lighting_rows(world, grid, grid_w, y0, y1, tone_lut);
        pthread_mutex_lock(&pool->mutex);
        if (++pool->done == 3) pthread_cond_signal(&pool->finished);
    }
    pthread_mutex_unlock(&pool->mutex);
    return NULL;
}

static wv_light_pool *wv_light_pool_create(void)
{
    wv_light_pool *pool = calloc(1, sizeof *pool);
    if (!pool) return NULL;
    if (pthread_mutex_init(&pool->mutex, NULL) != 0) { free(pool); return NULL; }
    if (pthread_cond_init(&pool->job, NULL) != 0) {
        pthread_mutex_destroy(&pool->mutex); free(pool); return NULL;
    }
    if (pthread_cond_init(&pool->finished, NULL) != 0) {
        pthread_cond_destroy(&pool->job); pthread_mutex_destroy(&pool->mutex); free(pool); return NULL;
    }
    int created = 0;
    for (; created < 3; ++created) {
        pool->workers[created].pool = pool;
        pool->workers[created].index = created + 1;
        if (pthread_create(&pool->threads[created], NULL, wv_light_worker_main, &pool->workers[created]) != 0) break;
    }
    if (created != 3) {
        pthread_mutex_lock(&pool->mutex); pool->stop = true;
        pthread_cond_broadcast(&pool->job); pthread_mutex_unlock(&pool->mutex);
        for (int i = 0; i < created; ++i) pthread_join(pool->threads[i], NULL);
        pthread_cond_destroy(&pool->finished); pthread_cond_destroy(&pool->job);
        pthread_mutex_destroy(&pool->mutex); free(pool); return NULL;
    }
    return pool;
}
#endif

static void wv_light_pool_destroy(void *ptr)
{
#if defined(TOD_HAVE_PTHREAD)
    wv_light_pool *pool = ptr;
    if (!pool) return;
    pthread_mutex_lock(&pool->mutex); pool->stop = true;
    pthread_cond_broadcast(&pool->job); pthread_mutex_unlock(&pool->mutex);
    for (int i = 0; i < 3; ++i) pthread_join(pool->threads[i], NULL);
    pthread_cond_destroy(&pool->finished); pthread_cond_destroy(&pool->job);
    pthread_mutex_destroy(&pool->mutex); free(pool);
#else
    (void)ptr;
#endif
}

static void wv_light_dispatch(tod_world_view *wv, tod_canvas *world, const uint16_t *grid, int32_t grid_w, const uint8_t (*tone_lut)[256])
{
#if defined(TOD_HAVE_PTHREAD)
    if (world->h >= 128) {
        if (!wv->light_pool) wv->light_pool = wv_light_pool_create();
        wv_light_pool *pool = wv->light_pool;
        if (pool) {
            pthread_mutex_lock(&pool->mutex);
            pool->world = world; pool->grid = grid; pool->grid_w = grid_w; pool->tone_lut = tone_lut;
            pool->done = 0; ++pool->generation;
            pthread_cond_broadcast(&pool->job);
            pthread_mutex_unlock(&pool->mutex);
            wv_apply_lighting_rows(world, grid, grid_w, 0, (world->h / 4) & ~15, tone_lut);
            pthread_mutex_lock(&pool->mutex);
            while (pool->done != 3) pthread_cond_wait(&pool->finished, &pool->mutex);
            pthread_mutex_unlock(&pool->mutex);
            return;
        }
    }
#else
    (void)wv;
#endif
    wv_apply_lighting_rows(world, grid, grid_w, 0, world->h, tone_lut);
}

static uint8_t wv_tone_lut[3][256];
static bool wv_tone_ready;

static void wv_apply_lighting(tod_world_view *wv, tod_canvas *world, const tod_game *g, int32_t cam_x, int32_t cam_y)
{
    if (!world || !world->rgba || !g || !g->level_loaded || world->w <= 0 || world->h <= 0)
        return;

    if (!wv->classic_mode && !wv_tone_ready) {
        for (uint32_t u = 0; u < 256; ++u) {
            uint32_t curve = u * u * (765u - 2u * u) / (255u * 255u);
            uint32_t v = (u * 55u + curve * 45u) / 100u;
            const uint32_t tint[3] = {106, 101, 94};
            for (int k = 0; k < 3; ++k) {
                uint32_t value = v * tint[k] / 100u;
                wv_tone_lut[k][u] = (uint8_t)(value > 255u ? 255u : value);
            }
        }
        wv_tone_ready = true;
    }
    int32_t gw = world->w, gh = world->h;

    int32_t grid_w = (gw + 15) / 16 + 1, grid_h = (gh + 15) / 16 + 1;
    size_t needed = (size_t)grid_w * (size_t)grid_h * 3u;
    if (needed > wv->light_grid_cap) {
        uint16_t *grown = realloc(wv->light_grid, needed * sizeof *grown);
        if (!grown) return;
        wv->light_grid = grown;
        wv->light_grid_cap = needed;
    }
    uint16_t *grid = wv->light_grid;

    const tod_world_level_info *lvl = tod_world_ini_find(&g->world_ini, g->level_name);
    int32_t amb_raw = lvl ? (int32_t)lvl->ambient_light : 80;
    int32_t amb = 52 + (amb_raw * 168) / 255;
    int zone = wv_zone(g->level_name);
    uint16_t br, bg, bb;
    if (wv->classic_mode) br = bg = bb = (uint16_t)amb;
    else if (zone == 0) {
        int32_t scaled = 36 + amb_raw * 112 / 255;
        br = (uint16_t)scaled; bg = (uint16_t)(scaled * 212 / 255); bb = (uint16_t)(scaled * 172 / 255);
    } else if (zone == 1) { br = 34; bg = 48; bb = 78; }
    else if (zone == 2) { br = 52; bg = 30; bb = 62; }
    else { br = 238; bg = 212; bb = 158; }

    size_t total_verts = (size_t)grid_w * (size_t)grid_h;
    for (size_t i = 0; i < total_verts; ++i) {
        grid[i * 3u + 0] = br;
        grid[i * 3u + 1] = bg;
        grid[i * 3u + 2] = bb;
    }

    for (int32_t li = 0; li < (int32_t)g->lex.light_count; ++li) {
        const tod_world_lex_light *lt = &g->lex.lights[li];
        if (lt->alt_state) continue;

        if (wv->classic_mode) {
            int32_t rx = (int32_t)lt->radius * 3 / 2;
            if (rx > 320) rx = 320;
            wv_add_light(grid, grid_w, grid_h, gw, gh, lt->x - cam_x, lt->y - cam_y,
                         rx, rx * 3 / 4, 160, 160, 160, 75);
            continue;
        }

        int32_t lr = (int32_t)(lt->rgba & 0xFFu), lg = (int32_t)((lt->rgba >> 8) & 0xFFu), lb = (int32_t)((lt->rgba >> 16) & 0xFFu);
        if (lr == 255 && lg == 255 && lb == 255) { lr = 285; lg = zone == 2 ? 128 : 205; lb = zone == 2 ? 42 : 95; }
        if (!(lr | lg | lb)) continue;

        int32_t flk = (int32_t)((g->tick / 4u + (uint64_t)li * 5u) % 8u);
        if (flk > 4) flk = 8 - flk;
        int32_t flick_pct = 92 + flk * 13 / 4;

        int32_t lx = lt->x - cam_x, ly = lt->y - cam_y;
        int32_t rx = (int32_t)lt->radius * 2 + 56;
        if (rx < 128) rx = 128;
        if (rx > 680) rx = 680;
        int32_t ry = (rx * 3) / 4;

        wv_add_light(grid, grid_w, grid_h, gw, gh, lx, ly, rx, ry, lr, lg, lb, (uint32_t)flick_pct);
    }

    if (!wv->classic_mode) {
    for (int32_t hi = 0; hi < TOD_GAME_PARTY; ++hi) {
        if (!g->party[hi].alive) continue;
        int32_t lx = (int32_t)(g->party[hi].x / 65536) - cam_x;
        int32_t ly = (int32_t)(g->party[hi].y / 65536) - cam_y - 24;
        int32_t rx = 300, ry = 225;
        int32_t lr = (hi == g->active_hero) ? 235 : 135;
        int32_t lg = (hi == g->active_hero) ? 198 : 118;
        int32_t lb = (hi == g->active_hero) ? 148 : 92;

        wv_add_light(grid, grid_w, grid_h, gw, gh, lx, ly, rx, ry, lr, lg, lb, 100);
        wv_status_light(grid, grid_w, grid_h, gw, gh, lx, ly, &g->party[hi].status);
    }

    for (size_t i = 0; i < g->actor_count; ++i) {
        const tod_game_actor *a = &g->actors[i];
        if (a->active && a->alive) wv_status_light(grid,grid_w,grid_h,gw,gh,(int32_t)(a->x / 65536)-cam_x,(int32_t)(a->y / 65536)-cam_y-24,&a->status);
    }
    for (size_t i = 0; i < TOD_GAME_MAX_PROJ; ++i) {
        const tod_game_proj *p = &g->projs[i];
        static const int col[6][4] = {{245,165,65,155},{285,125,22,235},{52,218,285,220},{235,178,52,200},{115,198,285,260},{228,58,285,225}};
        if (!p->active || p->element >= TOD_ELEM_COUNT) continue;
        if (p->element == TOD_ELEM_PHYSICAL && !p->aoe_radius && !p->burn_ticks && !p->freeze_ticks && !p->shock_ticks && !p->knockback_px && !p->chains_left) continue;
        const int *c = col[p->element];
        wv_add_light(grid,grid_w,grid_h,gw,gh,(int32_t)(p->x/65536)-cam_x,(int32_t)(p->y/65536)-cam_y,c[3],c[3]*3/4,c[0],c[1],c[2],100);
    }

    }
    wv_light_dispatch(wv, world, grid, grid_w, wv->classic_mode ? NULL : (const uint8_t (*)[256])wv_tone_lut);
}

static void wv_dialogue(const tod_world_view *wv, tod_canvas *c, const tod_game *g, int32_t bottom)
{
    if (!g->quests.dlg_active || c->w < 20 || bottom < 20) return;
    const tod_font *f = &wv->font;
    int32_t w = c->w < 560 ? c->w : 560;
    char lines[6][sizeof g->quests.dlg_text];
    size_t count = 0;
    const char *p = g->quests.dlg_text;
    while (*p && count < 6) {
        size_t n = 0, last_space = 0;
        while (p[n] && p[n] != '\n' && n + 1 < sizeof lines[0]) {
            lines[count][n] = p[n]; lines[count][n + 1] = '\0';
            if (tod_font_measure_text(f, lines[count], 1) > w - 16) break;
            if (p[n] == ' ') last_space = n;
            ++n;
        }
        if (p[n] && p[n] != '\n' && last_space) n = last_space;
        if (!n && *p != '\n') n = 1;
        memcpy(lines[count], p, n); lines[count][n] = '\0';
        ++count;
        p += n;
        while (*p == ' ' || *p == '\n') ++p;
    }
    int32_t h = 26 + (int32_t)count * 12;
    if (h > bottom) h = bottom;
    int32_t x = (c->w - w) / 2, y = bottom - h;
    tod_canvas_fill_rect(c, x, y, w, h, 25, 22, 21, 245);
    tod_canvas_frame_rect(c, x, y, w, h, 185, 151, 75, 255);
    char speaker[sizeof g->quests.dlg_speaker];
    snprintf(speaker, sizeof speaker, "%s", g->quests.dlg_speaker);
    wv_fit_text(f, speaker, w - 24);
    wv_text_rgba(c, f, x + 8, y + 5, speaker, 235, 193, 91);
    const char *hint = "[Space] Dismiss";
    int32_t hint_w = tod_font_measure_text(f, hint, 1);
    if (hint_w < w / 2)
        wv_text_rgba(c, f, x + w - hint_w - 8, y + 5, hint, 170, 160, 140);
    for (size_t line = 0; line < count; ++line)
        wv_text_rgba(c, f, x + 8, y + 20 + (int32_t)line * 12, lines[line], 240, 233, 215);
}

static void wv_float_spawn(tod_world_view *wv, int64_t x, int64_t y, uint8_t r, uint8_t g, uint8_t b, const char *label)
{
    size_t slot = 0;
    for (size_t i = 0; i < 24; ++i) {
        if (!wv->ftext[i].life) { slot = i; break; }
        if (wv->ftext[i].life < wv->ftext[slot].life) slot = i;
    }
    tod_wv_float_text *t = &wv->ftext[slot];
    t->x = (float)(x / 65536); t->y = (float)(y / 65536) - 36.0f;
    t->vy = -0.5f; t->r = r; t->g = g; t->b = b; t->life = t->max_life = 90;
    snprintf(t->text, sizeof t->text, "%s", label);
}

void tod_world_view_float_tick(tod_world_view *wv, const tod_game *g)
{
    if (!wv || !g) return;
    if (wv->ftext_transitions != g->transitions) {
        memset(wv->ftext, 0, sizeof wv->ftext);
        wv->ftext_primed = false;
        wv->ftext_transitions = g->transitions;
    }
    if (wv->ftext_primed && wv->ftext_last_tick == g->tick) return;
    for (size_t i = 0; i < 24; ++i) {
        tod_wv_float_text *t = &wv->ftext[i];
        if (t->life) { t->y += t->vy; --t->life; }
    }
    bool emit = wv->ftext_primed && !wv->fx_disabled && !wv->classic_mode;
    char label[32];
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
        const tod_game_hero *h = &g->party[i];
        int64_t delta = (int64_t)h->hp - wv->prev_hero_hp[i];
        if (emit && delta != 0) {
            snprintf(label, sizeof label, "%+" PRId64, delta);
            wv_float_spawn(wv, h->x, h->y, delta < 0 ? 255 : 80, delta < 0 ? 70 : 235, delta < 0 ? 65 : 120, label);
        }
        if (emit && h->level > wv->prev_hero_lvl[i])
            wv_float_spawn(wv, h->x, h->y, 255, 215, 70, "LEVEL UP!");
        wv->prev_hero_hp[i] = h->hp; wv->prev_hero_lvl[i] = h->level;
    }
    for (size_t i = 0; i < TOD_GAME_MAX_ACTORS; ++i) {
        const tod_game_actor *a = &g->actors[i];
        bool alive = i < g->actor_count && a->active && a->alive;
        int64_t damage = (int64_t)wv->prev_actor_hp[i] - (alive ? a->hp : 0);
        if (emit && !g->endgame_enabled && wv->prev_actor_hp[i] > 0 && damage > 0) {
            snprintf(label, sizeof label, "-%" PRId64, damage);
            wv_float_spawn(wv, alive ? a->x : wv->prev_actor_x[i],
                           alive ? a->y : wv->prev_actor_y[i], 255, 105, 45, label);
        }
        wv->prev_actor_hp[i] = alive && a->hostile ? a->hp : 0;
    }
    wv->ftext_primed = true; wv->ftext_last_tick = g->tick;
}

static int title_count(const tod_world_view *wv)
{
    return wv->title_view == 0 ? 7 : wv->title_view == 1 ? 3 : (int)wv->movie_count + 1;
}

void tod_world_view_open_credits(tod_world_view *wv)
{
    if (!wv) return;
    if (!wv->credits_text) {
        uint8_t *data = NULL; size_t len = 0;
        if (wv->vfs && tod_vfs_read_all(wv->vfs, "Config/Interfaces/credits.txt", 1024u * 1024u, &data, &len) == TOD_VFS_OK) {
            wv->credits_text = malloc(len + 1);
            if (wv->credits_text) { memcpy(wv->credits_text, data, len); wv->credits_text[len] = '\0'; }
            free(data);
        }
        if (!wv->credits_text) {
            const char fallback[] = "Throne of Darkness\nCreated by Click Entertainment\nPublished by Activision";
            wv->credits_text = malloc(sizeof fallback);
            if (wv->credits_text) memcpy(wv->credits_text, fallback, sizeof fallback);
        }
        if (wv->credits_text) {
            wv->credits_lines = 1;
            for (const char *p = wv->credits_text; *p; ++p) if (*p == '\n') ++wv->credits_lines;
        }
    }
    wv->title_view = 3;
    wv->credits_scroll = 0.0f;
}

int tod_world_view_title_hit(const tod_world_view *wv, int32_t cw, int32_t ch, int32_t mx, int32_t my)
{
    if (!wv || !wv->show_title || wv->show_options || wv->title_view == 3) return -1;
    int count = title_count(wv), cols = wv->title_view == 2 ? 2 : 1;
    int rows = (count + cols - 1) / cols, width = cw < 700 ? cw - 20 : 680;
    int x = (cw - width) / 2, y = ch / 2 - rows * 24 / 2;
    if (mx < x || mx >= x + width || my < y || my >= y + rows * 24) return -1;
    int index = ((mx - x) * cols / width) * rows + (my - y) / 24;
    return index < count ? index : -1;
}

static void wv_title_render(tod_world_view *wv, tod_canvas *c)
{
    const tod_font *f = &wv->font;
    tod_canvas_clear(c, 13, 12, 17, 255);
    wv_blit_fit_rgba(c, 0, 0, c->w, c->h, &wv->ui.title_bg);
    if (wv->ui.title_logo.rgba)
        wv_blit_fit_rgba(c, 0, 15, c->w, c->h / 4, &wv->ui.title_logo);
    else
        wv_text(c, f, 20, 25, "THRONE OF DARKNESS - todport");
    if (wv->title_view == 3) {
        tod_canvas_fill_rect(c, 0, 0, c->w, c->h, 13, 12, 17, 255);
        const char *p = wv->credits_text ? wv->credits_text : "Credits unavailable";
        int line = 0, spacing = f->glyph_h + 6;
        while (*p) {
            const char *end = strchr(p, '\n');
            size_t len = end ? (size_t)(end - p) : strlen(p);
            char text[512];
            if (len >= sizeof text) len = sizeof text - 1;
            memcpy(text, p, len); text[len] = '\0';
            if (len && text[len - 1] == '\r') text[len - 1] = '\0';
            int y = c->h - (int)wv->credits_scroll + line * spacing;
            if (y >= 0 && y + f->glyph_h < c->h) {
                wv_fit_text(f, text, c->w - 20);
                wv_text(c, f, (c->w - tod_font_measure_text(f, text, 1)) / 2, y, text);
            }
            ++line;
            if (!end) break;
            p = end + 1;
        }
        return;
    }
    int count = title_count(wv), cols = wv->title_view == 2 ? 2 : 1;
    int rows = (count + cols - 1) / cols, width = c->w < 700 ? c->w - 20 : 680;
    int x = (c->w - width) / 2, y = c->h / 2 - rows * 24 / 2;
    tod_canvas_fill_rect(c, x, y, width, rows * 24, 18, 15, 17, 235);
    tod_canvas_frame_rect(c, x, y, width, rows * 24, 170, 140, 80, 255);
    static const char *const main_rows[] = {"New Campaign", "Continue Autosave", "Procedural Endgame", "Cinematics", "Options", "Credits", "Quit"};
    static const char *const diffs[] = {"Base", "Easy", "Medium", "Hard"};
    for (int i = 0; i < count; ++i) {
        char label[128];
        if (wv->title_view == 0) snprintf(label, sizeof label, "%s", main_rows[i]);
        else if (wv->title_view == 1) {
            if (i == 0) snprintf(label, sizeof label, "Difficulty: %s", diffs[wv->selected_diff % 4]);
            else snprintf(label, sizeof label, "%s", i == 1 ? "Start Campaign" : "Back");
        } else if ((size_t)i == wv->movie_count) snprintf(label, sizeof label, "Back");
        else { const char *name = strrchr(wv->movie_paths[i], '/'); snprintf(label, sizeof label, "%s", name ? name + 1 : wv->movie_paths[i]); }
        int px = x + (i / rows) * (width / cols), py = y + (i % rows) * 24;
        if (i == wv->title_cursor) tod_canvas_fill_rect(c, px + 2, py + 1, width / cols - 4, 22, 75, 58, 38, 255);
        wv_fit_text(f, label, width / cols - 16);
        wv_text(c, f, px + 8, py + 5, label);
    }
    if (wv->movie_title[0]) wv_text(c, f, 20, c->h - 30, wv->movie_title);
    if (wv->show_options) wv_options_render(wv, c);
}

static void wv_movie_render(const tod_world_view *wv, tod_canvas *c)
{
    tod_canvas_clear(c, 10, 9, 14, 255);
    if (wv->movie_rgba && wv->movie_w && wv->movie_h) {
        tod_s8_image img = {0};
        img.rgba = (uint8_t *)wv->movie_rgba; img.width = wv->movie_w; img.height = wv->movie_h;
        wv_blit_fit_rgba(c, 0, 0, c->w, c->h - 25, &img);
    } else {
        char line[128];
        tod_canvas_frame_rect(c, 30, 30, c->w - 60, c->h - 75, 170, 140, 80, 255);
        wv_text(c, &wv->font, 50, c->h / 2 - 30, wv->movie_title);
        snprintf(line, sizeof line, "%ux%u  %u/%u", wv->movie_w, wv->movie_h, wv->movie_frame, wv->movie_total_frames);
        wv_text(c, &wv->font, 50, c->h / 2, line);
    }
    const char *skip = "Space / Esc / Click: Skip";
    wv_text(c, &wv->font, 20, c->h - 20, skip);
    int32_t left = 30 + tod_font_measure_text(&wv->font, skip, 1);
    const char *title = wv->movie_title;
    while (*title && tod_font_measure_text(&wv->font, title, 1) > c->w - left - 10)
        ++title;
    wv_text(c, &wv->font, c->w - 10 - tod_font_measure_text(&wv->font, title, 1), c->h - 20, title);
}

static void wv_world_labels(tod_world_view *wv, tod_canvas *c, const tod_game *g, int32_t cam_x, int32_t cam_y)
{
    const tod_font *f = &wv->compact_font;
    char hover[160] = "";
    int64_t best = 34 * 34 + 1;
    const uint8_t gold[3] = {235, 196, 120};
    if (wv->mouse_x < 0 || wv->mouse_y < 0 || wv->mouse_x >= c->w || wv->mouse_y >= c->h)
        best = -1;
    for (size_t i = 0; i < TOD_GAME_MAX_LOOT; ++i) {
        const tod_game_loot *l = &g->loot[i];
        if (!l->active) continue;
        int64_t x = (int64_t)l->x - cam_x, y = (int64_t)l->y - cam_y;
        if (x < 0 || y < 0 || x >= c->w || y >= c->h) continue;
        uint8_t rgb[3];
        wv_rarity_rgb(l->rarity, rgb);
        switch (l->kind) {
        case TOD_LOOT_GOLD: memcpy(rgb, (uint8_t[]){239, 193, 82}, 3); break;
        case TOD_LOOT_HP_POTION: memcpy(rgb, (uint8_t[]){239, 93, 93}, 3); break;
        case TOD_LOOT_KI_POTION: memcpy(rgb, (uint8_t[]){94, 143, 235}, 3); break;
        case TOD_LOOT_ANTIDOTE: memcpy(rgb, (uint8_t[]){110, 210, 105}, 3); break;
        case TOD_LOOT_RESTORATIVE: memcpy(rgb, (uint8_t[]){235, 170, 70}, 3); break;
        default: break;
        }
        char label[160];
        if (l->kind == TOD_LOOT_WAYSTONE)
            snprintf(label, sizeof label, "%s (D%" PRIu32 ")", l->name, l->waystone_depth);
        else
            snprintf(label, sizeof label, "%s", l->name);
        if (wv->alt_held) {
            int32_t y_label = (int32_t)y - f->glyph_h - 12;
            if (y_label < 0) y_label = 0;
            wv_pill(c, f, (int32_t)x, y_label, label, rgb);
        }
        int64_t dx = x - wv->mouse_x, dy = y - wv->mouse_y, d = dx * dx + dy * dy;
        if (d < best) { best = d; snprintf(hover, sizeof hover, "%s", label); }
    }
    for (size_t i = 0; i < g->actor_count; ++i) {
        const tod_game_actor *a = &g->actors[i];
        if (!a->active || !a->alive || best < 0) continue;
        int64_t dx = a->x / 65536 - cam_x - wv->mouse_x, dy = a->y / 65536 - cam_y - wv->mouse_y;
        if (dx < -34 || dx > 34 || dy < -34 || dy > 34) continue;
        int64_t d = dx * dx + dy * dy;
        if (d < best) { best = d; snprintf(hover, sizeof hover, "%s  HP %" PRId32 "/%" PRId32, a->display_name, a->hp, a->max_hp); }
    }
    for (size_t i = 0; i < (g->level_loaded ? g->lex.portal_count : 0); ++i) {
        const tod_world_lex_portal *p = &g->lex.portals[i];
        if (p->alt_state || !p->dest_level[0] || best < 0) continue;
        int64_t dx = (int64_t)p->x - cam_x - wv->mouse_x, dy = (int64_t)p->y - cam_y - wv->mouse_y;
        if (dx < -34 || dx > 34 || dy < -34 || dy > 34) continue;
        int64_t d = dx * dx + dy * dy;
        if (d < best) { best = d; snprintf(hover, sizeof hover, "Enter: %s", p->dest_level); }
    }
    for (size_t i = 0; g->endgame_enabled && i < g->entrance_count; ++i) {
        const tod_endgame_entrance *e = &g->entrances[i];
        if (!e->active || best < 0) continue;
        int64_t dx = (int64_t)e->x - cam_x - wv->mouse_x, dy = (int64_t)e->y - cam_y - wv->mouse_y;
        if (dx < -34 || dx > 34 || dy < -34 || dy > 34) continue;
        int64_t d = dx * dx + dy * dy;
        if (d < best) { best = d; snprintf(hover, sizeof hover, "Enter: %s", e->dest_level[0] ? e->dest_level : e->label); }
    }
    if (hover[0]) {
        int32_t y = wv->mouse_y - f->glyph_h - 10;
        if (y < 0) y = 0;
        wv_pill(c, f, wv->mouse_x, y, hover, gold);
    }
}

static void wv_defeat(tod_canvas *c, const tod_font *f, const tod_game *g)
{
    bool dead = true;
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) if (g->party[i].alive) dead = false;
    if (!g->hardcore_dead && !dead) return;
    char title[] = "CLAN DEFEATED";
    char detail[96];
    snprintf(detail, sizeof detail, "%s", g->hardcore_dead ?
             "Hardcore Clan Fallen - Press Esc for Options / Main Menu" :
             "Reviving at Mori Shrine - Press O / Esc for Load / Options");
    int32_t width = c->w < 520 ? c->w : 520, x = (c->w - width) / 2, y = c->h / 2 - 30;
    tod_canvas_fill_rect(c, x, y, width, 60, 48, 8, 14, 240);
    tod_canvas_frame_rect(c, x, y, width, 60, 193, 148, 65, 255);
    wv_fit_text(f, detail, width - 12);
    wv_text_rgba(c, f, (c->w - tod_font_measure_text(f, title, 1)) / 2, y + 10, title, 239, 196, 110);
    wv_text_rgba(c, f, (c->w - tod_font_measure_text(f, detail, 1)) / 2, y + 34, detail, 230, 211, 176);
}

void tod_world_view_render(tod_world_view *wv, tod_canvas *canvas, const tod_game *g)
{
    if (!wv || !canvas)
        return;
    if (wv->playing_movie) { tod_canvas_clear(canvas, 0, 0, 0, 255); wv_movie_render(wv, canvas); return; }
    if (wv->show_title) { tod_canvas_clear(canvas, 0, 0, 0, 255); wv_title_render(wv, canvas); return; }
    if (!g) {
        tod_canvas_clear(canvas, 0, 0, 0, 255);
        return;
    }

    wv_sync_level(wv, g);
    const bool orig_ui = wv_orig_ui(wv, canvas->w, canvas->h);
    tod_coop_hud hud;
    tod_coop_hud_layout(&hud, &g->coop, canvas->w, canvas->h);
    int32_t gw = canvas->w;
    int32_t gh = orig_ui ? canvas->h : (hud.gameplay_h > 0 ? hud.gameplay_h : canvas->h);
    int32_t cam_x = (int32_t)g->cam_x, cam_y = (int32_t)g->cam_y;
    bool interpolate = !wv->classic_mode && wv->interp_valid && wv->interp_transitions == g->transitions && wv->interp_alpha < 0.999f;
    if (interpolate) {
        cam_x = wv_lerp_i32(wv->prev_cam_x, cam_x, wv->interp_alpha);
        cam_y = wv_lerp_i32(wv->prev_cam_y, cam_y, wv->interp_alpha);
    }
    uint64_t now = tod_now_ns();
    if (!wv->transition_fade_primed || g->transitions != wv->transition_fade_last) {
        wv->transition_fade_ns = wv->transition_fade_primed && !wv->classic_mode && !wv->fx_disabled ? now : 0;
        wv->transition_fade_last = g->transitions;
        wv->transition_fade_primed = true;
    }
    if (!wv->classic_mode && !wv->fx_disabled) {
        float target_x = (float)cam_x, target_y = (float)cam_y;
        float dx = target_x - wv->smooth_cam_x, dy = target_y - wv->smooth_cam_y;
        if (!wv->smooth_cam_valid || wv->smooth_cam_transitions != g->transitions ||
            wv->smooth_cam_w != canvas->w || wv->smooth_cam_h != canvas->h ||
            (fabsf(dx) < 0.05f && fabsf(dy) < 0.05f) || dx * dx + dy * dy > 160.0f * 160.0f) {
            wv->smooth_cam_x = target_x;
            wv->smooth_cam_y = target_y;
        } else {
            float dt = now >= wv->smooth_cam_ns ? (float)(now - wv->smooth_cam_ns) * 1e-9f : 0.0f;
            if (dt > 0.1f) dt = 0.1f;
            float factor = 1.0f - expf(-dt * 18.0f);
            wv->smooth_cam_x += dx * factor;
            wv->smooth_cam_y += dy * factor;
        }
        wv->smooth_cam_ns = now;
        wv->smooth_cam_transitions = g->transitions;
        wv->smooth_cam_w = canvas->w;
        wv->smooth_cam_h = canvas->h;
        wv->smooth_cam_valid = true;
        cam_x = (int32_t)lroundf(wv->smooth_cam_x);
        cam_y = (int32_t)lroundf(wv->smooth_cam_y);
    } else {
        wv->smooth_cam_valid = false;
        wv->transition_fade_ns = 0;
    }
    wv->view_cam_x = cam_x;
    wv->view_cam_y = cam_y;
    wv->view_cam_valid = true;
    tod_canvas world = *canvas;

    world.h = gh;
    const tod_font *font = &wv->font;
    const tod_world_lex *lex = &g->lex;
    const tod_game_hero *hero = g->active_hero < TOD_GAME_PARTY ? &g->party[g->active_hero] : NULL;

    if (lex->sprite_count > wv->bg_dynamic_capacity) {
        uint8_t *p = realloc(wv->bg_dynamic_ns, lex->sprite_count);
        if (p) { wv->bg_dynamic_ns = p; wv->bg_dynamic_capacity = lex->sprite_count; }
    }
    if (lex->sprite_count > wv->sprite_bounds_capacity &&
        lex->sprite_count <= SIZE_MAX / sizeof(wv_sprite_bounds)) {
        void *p = realloc(wv->sprite_bounds, lex->sprite_count * sizeof(wv_sprite_bounds));
        if (p) { wv->sprite_bounds = p; wv->sprite_bounds_capacity = lex->sprite_count; }
    }
    uint8_t *dynamic_ns = wv->bg_dynamic_ns;
    uint8_t empty_dynamic = 0;
    if (!lex->sprite_count) dynamic_ns = &empty_dynamic;
    if (lex->sprite_count > wv->bg_dynamic_capacity) dynamic_ns = NULL;
    bool cache_safe = dynamic_ns && lex->sprite_count <= wv->sprite_bounds_capacity && g->level_loaded && gw > 0 && gh > 0 && gw <= 4096 && gh <= 4096 &&
                      cam_x >= INT32_MIN + 128 && cam_y >= INT32_MIN + 128;
    /* Hash fields individually: object padding is not necessarily initialized. */
    uint64_t raw_hash = UINT64_C(0xcbf29ce484222325);
#define BG_MIX(v) (raw_hash = (raw_hash ^ (uint64_t)(v)) * UINT64_C(0x100000001b3))
    if (cache_safe) {
        BG_MIX(lex->grid_cell_count); BG_MIX(lex->link_count);
        BG_MIX(lex->res_count); BG_MIX(lex->sprite_count);
        BG_MIX(wv->rex_count); BG_MIX(g->transitions);
        for (size_t i = 0; i < sizeof g->emlt_opened / sizeof g->emlt_opened[0]; ++i)
            BG_MIX(g->emlt_opened[i]);
        for (size_t i = 0; i < lex->grid_cell_count; ++i) {
            const tod_world_lex_cell *c = &lex->grid_cells[i];
            BG_MIX(c->u); BG_MIX(c->v); BG_MIX(c->link_idx);
        }
        for (size_t i = 0; i < lex->link_count; ++i) {
            BG_MIX(lex->links[i].res_idx); BG_MIX(lex->links[i].pal_idx);
        }
        for (size_t i = 0; i < lex->res_count; ++i) {
            const tod_world_lex_res *r = &lex->resources[i];
            BG_MIX(r->kind); BG_MIX(r->w); BG_MIX(r->h); BG_MIX(r->frames);
            for (size_t j = 0; j < sizeof r->name; ++j) BG_MIX((unsigned char)r->name[j]);
            BG_MIX(wv->lex_res_rex[i]); BG_MIX(wv->lex_res_entry[i]);
        }
        for (size_t i = 0; i < lex->sprite_count; ++i) {
            const tod_world_lex_sprite *s = &lex->sprites[i];
            BG_MIX(s->x); BG_MIX(s->y); BG_MIX(s->flags); BG_MIX(s->res_idx);
            BG_MIX(s->pal_idx); BG_MIX(s->speed_bits); BG_MIX(s->pal_or_mode);
            BG_MIX(s->extra); BG_MIX(s->alt_state); BG_MIX(s->is_anim);
            BG_MIX(s->loop_anim); BG_MIX(s->in_sortable); BG_MIX(s->sort_y);
            BG_MIX(s->sort_group); BG_MIX(s->emlt_id); BG_MIX(s->emlt_state);
        }
    }
#undef BG_MIX
    bool static_hit = cache_safe && wv->bg_static_valid &&
        raw_hash == wv->bg_static_raw_hash;
    if (cache_safe && !static_hit) memset(dynamic_ns, 0, lex->sprite_count);
    uint64_t bg_sprite_hash = static_hit ? wv->bg_static_hash : raw_hash;
    bool has_dynamic = static_hit && wv->bg_static_has_dynamic;
    for (size_t i = 0; cache_safe && !static_hit && i < lex->sprite_count; ++i) {
        const tod_world_lex_sprite *sp = &lex->sprites[i];
        wv_sprite_bounds *bounds = wv->sprite_bounds;
        int64_t mx = 1024, my = 1024;
        if (sp->res_idx < lex->res_count) {
            const tod_world_lex_res *res = &lex->resources[sp->res_idx];
            mx = res->w ? res->w : 1024;
            my = res->h ? res->h : 1024;
        }
        bounds[i] = (wv_sprite_bounds){(int64_t)sp->x - mx, (int64_t)sp->x + mx,
                                       (int64_t)sp->y - my, (int64_t)sp->y + my};
        bool opened = sp->emlt_id >= 0 && sp->emlt_id < 512 &&
            (g->emlt_opened[(size_t)sp->emlt_id >> 6] & (UINT64_C(1) << ((unsigned)sp->emlt_id & 63u)));
        if (!sp->in_sortable && !(sp->emlt_id >= 0 ? sp->emlt_state != (uint8_t)opened : sp->alt_state) &&
            sp->res_idx < lex->res_count && sp->is_anim &&
            lex->resources[sp->res_idx].frames > 1 && sp->loop_anim) {
            dynamic_ns[i] = 1; has_dynamic = true;
        }
    }
    for (size_t j = 0; cache_safe && !static_hit && has_dynamic && j < lex->sprite_count; ++j) {
        const tod_world_lex_sprite *sp = &lex->sprites[j];
        bool opened = sp->emlt_id >= 0 && sp->emlt_id < 512 &&
            (g->emlt_opened[(size_t)sp->emlt_id >> 6] & (UINT64_C(1) << ((unsigned)sp->emlt_id & 63u)));
        if (dynamic_ns[j] || sp->in_sortable || sp->res_idx >= lex->res_count ||
            (sp->emlt_id >= 0 ? sp->emlt_state != (uint8_t)opened : sp->alt_state)) continue;
        const tod_world_lex_res *res = &lex->resources[sp->res_idx];
        int64_t mx = res->w ? (int64_t)res->w : 1024, my = res->h ? (int64_t)res->h : 1024;
        for (size_t a = 0; a < j; ++a) if (dynamic_ns[a]) {
            const tod_world_lex_sprite *other = &lex->sprites[a];
            const tod_world_lex_res *r = &lex->resources[other->res_idx];
            int64_t ox = r->w ? (int64_t)r->w : 1024, oy = r->h ? (int64_t)r->h : 1024;
            int64_t dx = (int64_t)sp->x - other->x, dy = (int64_t)sp->y - other->y;
            if (dx >= -mx - ox && dx <= mx + ox && dy >= -my - oy && dy <= my + oy) {
                dynamic_ns[j] = 1; break;
            }
        }
    }
    if (cache_safe && !static_hit) {
        wv->bg_static_raw_hash = raw_hash;
        wv->bg_static_hash = bg_sprite_hash; wv->bg_static_has_dynamic = has_dynamic;
        wv->bg_static_valid = true;
    }
    bool cache_hit = cache_safe && wv->bg_valid && wv->bg_cache.rgba &&
        wv->bg_cache.w >= gw && wv->bg_cache.h >= gh && wv->bg_transitions == g->transitions &&
        wv->bg_sprite_hash == bg_sprite_hash &&
        memcmp(wv->bg_emlt_opened, g->emlt_opened, sizeof wv->bg_emlt_opened) == 0 &&
        cam_x >= wv->bg_cam_x && cam_y >= wv->bg_cam_y &&
        (int64_t)cam_x + gw <= (int64_t)wv->bg_cam_x + wv->bg_cache.w &&
        (int64_t)cam_y + gh <= (int64_t)wv->bg_cam_y + wv->bg_cache.h;
    if (!cache_hit && cache_safe) {
        int32_t cw = gw > 3840 ? 4096 : gw + 256;
        int32_t ch = gh > 3840 ? 4096 : gh + 256;
        int32_t new_x = (int32_t)((int64_t)cam_x - (cw - gw < 128 ? cw - gw : 128));
        int32_t new_y = (int32_t)((int64_t)cam_y - (ch - gh < 128 ? ch - gh : 128));
        int64_t dx = (int64_t)new_x - wv->bg_cam_x, dy = (int64_t)new_y - wv->bg_cam_y;
        bool scroll = wv->bg_valid && wv->bg_cache.rgba && wv->bg_cache.w == cw && wv->bg_cache.h == ch &&
            wv->bg_transitions == g->transitions && wv->bg_sprite_hash == bg_sprite_hash &&
            memcmp(wv->bg_emlt_opened, g->emlt_opened, sizeof wv->bg_emlt_opened) == 0 &&
            llabs(dx) < cw && llabs(dy) < ch &&
            (cw - llabs(dx)) * (ch - llabs(dy)) * 4 >= (int64_t)cw * ch;
        if (wv->bg_cache.w != cw || wv->bg_cache.h != ch) {
            tod_canvas_free(&wv->bg_cache);
            (void)tod_canvas_init(&wv->bg_cache, cw, ch);
        }
        wv->bg_valid = false;
        if (wv->bg_cache.rgba) {
            wv->bg_cam_x = new_x;
            wv->bg_cam_y = new_y;
            wv->bg_transitions = g->transitions;
            wv->bg_sprite_hash = bg_sprite_hash;
            memcpy(wv->bg_emlt_opened, g->emlt_opened, sizeof wv->bg_emlt_opened);
            struct { int32_t x, y, w, h; } dirty[2];
            int dirty_count = 0;
            if (scroll) {
                int32_t ax = (int32_t)llabs(dx), ay = (int32_t)llabs(dy);
                int32_t dest_x = dx < 0 ? ax : 0, src_x = dx > 0 ? ax : 0;
                int32_t dest_y = dy < 0 ? ay : 0, src_y = dy > 0 ? ay : 0;
                int32_t rows = ch - ay;
                for (int32_t n = 0; n < rows; ++n) {
                    int32_t row = dy < 0 ? rows - 1 - n : n;
                    memmove(wv->bg_cache.rgba + (size_t)(dest_y + row) * wv->bg_cache.stride + (size_t)dest_x * 4u,
                            wv->bg_cache.rgba + (size_t)(src_y + row) * wv->bg_cache.stride + (size_t)src_x * 4u,
                            (size_t)(cw - ax) * 4u);
                }
                if (ay) { dirty[dirty_count].x = 0; dirty[dirty_count].y = dy > 0 ? ch - ay : 0; dirty[dirty_count].w = cw; dirty[dirty_count++].h = ay; }
                if (ax) { dirty[dirty_count].x = dx > 0 ? cw - ax : 0; dirty[dirty_count].y = dest_y; dirty[dirty_count].w = ax; dirty[dirty_count++].h = rows; }
            } else {
                dirty[0].x = 0; dirty[0].y = 0; dirty[0].w = cw; dirty[0].h = ch; dirty_count = 1;
            }
            for (int d = 0; d < dirty_count; ++d) {
            int32_t rx = dirty[d].x, ry = dirty[d].y, rw = dirty[d].w, rh = dirty[d].h;
            for (int32_t y = ry; y < ry + rh; ++y) {
                uint8_t *p = wv->bg_cache.rgba + (size_t)y * wv->bg_cache.stride + (size_t)rx * 4u;
                for (int32_t x = 0; x < rw; ++x, p += 4) { p[0] = p[1] = p[2] = 0; p[3] = 255; }
            }
            for (size_t i = 0; i < lex->grid_cell_count; ++i) {
                const tod_world_lex_cell *cell = &lex->grid_cells[i];
                if (cell->link_idx >= lex->link_count) continue;
                const tod_world_lex_link *lnk = &lex->links[cell->link_idx];
                if (lnk->res_idx >= lex->res_count) continue;
                int64_t x = 128 * ((int64_t)cell->u + cell->v) - wv->bg_cam_x;
                int64_t y = 64 * ((int64_t)cell->v - cell->u) - 64 - wv->bg_cam_y;
                if (x < -384 || x >= cw + 384 || y < -256 || y >= ch + 256) continue;
                const tod_s8_image *img = wv_get_level_frame(wv, lex, lnk->res_idx, lnk->pal_idx, 0);
                if (img) wv_blit_s8_clip(&wv->bg_cache, (int32_t)x, (int32_t)y, img, rx, ry, rw, rh);
            }
            for (size_t i = 0; i < lex->sprite_count; ++i) {
                const tod_world_lex_sprite *sp = &lex->sprites[i];
                bool opened = sp->emlt_id >= 0 && sp->emlt_id < 512 &&
                    (g->emlt_opened[(size_t)sp->emlt_id >> 6] & (UINT64_C(1) << ((unsigned)sp->emlt_id & 63u)));
                if (sp->in_sortable || dynamic_ns[i] || (sp->emlt_id >= 0 ? sp->emlt_state != (uint8_t)opened : sp->alt_state) || sp->res_idx >= lex->res_count) continue;
                const tod_world_lex_res *res = &lex->resources[sp->res_idx];
                int64_t x = (int64_t)sp->x - wv->bg_cam_x, y = (int64_t)sp->y - wv->bg_cam_y;
                const wv_sprite_bounds *b = &((const wv_sprite_bounds *)wv->sprite_bounds)[i];
                if (wv->bg_cam_x > b->max_x || (int64_t)wv->bg_cam_x + cw <= b->min_x ||
                    wv->bg_cam_y > b->max_y || (int64_t)wv->bg_cam_y + ch <= b->min_y) continue;
                uint16_t frame = 0;
                if (sp->is_anim && res->frames > 1) {
                    if (sp->extra > 0 && sp->extra < res->frames) frame = (uint16_t)sp->extra;
                    else if (opened) frame = (uint16_t)(res->frames - 1u);
                }
                const tod_s8_image *img = wv_get_level_frame(wv, lex, sp->res_idx, sp->pal_idx, frame);
                if (img) wv_blit_s8_clip(&wv->bg_cache, (int32_t)x, (int32_t)y, img, rx, ry, rw, rh);
            }
            }
            wv->bg_valid = true;
            cache_hit = true;
        }
    }
    if (cache_hit) {
        size_t src_x = (size_t)((int64_t)cam_x - (int64_t)wv->bg_cam_x);
        size_t src_y = (size_t)((int64_t)cam_y - (int64_t)wv->bg_cam_y);
        if (src_x == 0 && (size_t)gw * 4u == world.stride && world.stride == wv->bg_cache.stride)
            memcpy(world.rgba, wv->bg_cache.rgba + src_y * wv->bg_cache.stride, (size_t)gh * world.stride);
        else for (int32_t y = 0; y < gh; ++y)
            memcpy(world.rgba + (size_t)y * world.stride,
                   wv->bg_cache.rgba + (src_y + (size_t)y) * wv->bg_cache.stride + src_x * 4u,
                   (size_t)gw * 4u);
        if (gh < canvas->h) tod_canvas_fill_rect(canvas, 0, gh, canvas->w, canvas->h - gh, 0, 0, 0, 255);
    } else tod_canvas_clear(canvas, 0, 0, 0, 255);

    if (!g->level_loaded) {
        for (int32_t y = -(int32_t)(((int64_t)cam_y % 64 + 64) % 64); y < gh; y += 64)
            for (int32_t x = -(int32_t)(((int64_t)cam_x % 64 + 64) % 64); x < gw; x += 64) {
                uint8_t shade = ((int64_t)x + cam_x + y + cam_y) % 128 ? 33 : 37;
                tod_canvas_fill_rect(&world, x, y, 63, 63, shade, shade + 4, shade + 7, 255);
            }
        if (cam_x >= 580 - gw && cam_x <= 680 && cam_y >= 380 - gh && cam_y <= 480) {
            tod_canvas_fill_rect(&world, 580 - cam_x, 380 - cam_y, 101, 101, 61, 65, 75, 255);
            tod_canvas_frame_rect(&world, 580 - cam_x, 380 - cam_y, 101, 101, 115, 119, 130, 255);
            tod_canvas_frame_rect(&world, 586 - cam_x, 386 - cam_y, 89, 89, 83, 87, 98, 255);
        }
    }

    if (!cache_hit && g->level_loaded && lex->grid_cell_count > 0 && lex->link_count > 0) {
        for (size_t i = 0; i < lex->grid_cell_count; ++i) {
            const tod_world_lex_cell *cell = &lex->grid_cells[i];
            if (cell->link_idx >= lex->link_count)
                continue;
            const tod_world_lex_link *lnk = &lex->links[cell->link_idx];
            if (lnk->res_idx >= lex->res_count)
                continue;
            int64_t px = 128 * ((int64_t)cell->u + (int64_t)cell->v);
            int64_t py = 64 * ((int64_t)cell->v - (int64_t)cell->u) - 64;
            int64_t sx = px - cam_x, sy = py - cam_y;
            if (sx < -384 || sx >= gw + 384 || sy < -256 || sy >= gh + 256)
                continue;
            const tod_s8_image *timg = wv_get_level_frame(wv, lex, lnk->res_idx, lnk->pal_idx, 0);
            if (timg)
                tod_canvas_blit_s8(&world, (int32_t)sx, (int32_t)sy, timg, false, 255, 255, 255);
        }
    }

    enum { CAP = 4096, LEX_SPRITE = 0, PORTAL, ENTRANCE, PROP, LOOT, HERO, ACTOR };
    if (!wv->draw_queue)
        wv->draw_queue = malloc(CAP * sizeof(wv_draw_item));
    wv_draw_item *queue = wv->draw_queue;
    size_t count = 0;
    /* Queue actors and markers before scenery so the cap favors gameplay. */
    for (unsigned kind = PORTAL; queue && kind <= ACTOR; ++kind) {
        size_t limit = kind == PORTAL ? (g->level_loaded ? lex->portal_count : 0) :
                       kind == ENTRANCE ? (g->endgame_enabled ? g->entrance_count : 0) :
                       kind == PROP ? (g->endgame_enabled ? g->prop_count : 0) :
                       kind == LOOT ? TOD_GAME_MAX_LOOT :
                       kind == HERO ? TOD_GAME_PARTY : g->actor_count;
        for (size_t i = 0; i < limit && count < CAP; ++i) {
            int32_t wx, wy;
            if (kind == PORTAL) {
                const tod_world_lex_portal *p = &lex->portals[i];
                if (p->alt_state || !p->dest_level[0])
                    continue;
                wx = p->x;
                wy = p->y;
            } else if (kind == ENTRANCE) {
                const tod_endgame_entrance *e = &g->entrances[i];
                if (!e->active)
                    continue;
                wx = e->x;
                wy = e->y;
            } else if (kind == PROP) {
                const tod_endgame_prop *p = &g->props[i];
                if (!p->active)
                    continue;
                wx = p->x;
                wy = p->y;
            } else if (kind == LOOT) {
                if (!g->loot[i].active)
                    continue;
                wx = g->loot[i].x;
                wy = g->loot[i].y;
            } else if (kind == HERO) {
                bool interp_hero = interpolate && wv->prev_hero_tag[i] == wv_hero_tag(&g->party[i]);
                wx = (int32_t)((interp_hero ? wv_lerp_i64(wv->prev_hero_x[i], g->party[i].x, wv->interp_alpha) : g->party[i].x) / 65536);
                wy = (int32_t)((interp_hero ? wv_lerp_i64(wv->prev_hero_y[i], g->party[i].y, wv->interp_alpha) : g->party[i].y) / 65536);
            } else {
                if (!g->actors[i].active)
                    continue;
                bool interp_actor = interpolate && i < wv->prev_actor_count &&
                                    wv->prev_actor_active[i] &&
                                    wv->prev_actor_tag[i] == wv_actor_tag(&g->actors[i]);
                wx = (int32_t)((interp_actor ? wv_lerp_i64(wv->prev_actor_x[i], g->actors[i].x, wv->interp_alpha) : g->actors[i].x) / 65536);
                wy = (int32_t)((interp_actor ? wv_lerp_i64(wv->prev_actor_y[i], g->actors[i].y, wv->interp_alpha) : g->actors[i].y) / 65536);
            }
            int64_t x = (int64_t)wx - cam_x, y = (int64_t)wy - cam_y;
            if (x >= -320 && x < (int64_t)gw + 320 && y >= -240 && y < (int64_t)gh + 240) {
                int32_t sx = (int32_t)x, sy = (int32_t)y;
                int32_t hw = (kind == HERO || kind == ACTOR) ? 48 : 32;
                int32_t top = (kind == HERO || kind == ACTOR) ? 104 : 64;
                int32_t bot = (kind == HERO || kind == ACTOR) ? 20 : 24;
                queue[count] = (wv_draw_item){
                    .sort_y = wy, .tie = (int32_t)count,
                    .screen_x = sx, .screen_y = sy,
                    .world_x = wx, .world_y = wy, .sort_group = -1,
                    .bl = sx - hw, .bt = sy - top, .br = sx + hw, .bb = sy + bot,
                    .kind = (uint8_t)kind, .idx = (uint32_t)i, .frame = 0
                };
                ++count;
            }
        }
    }
    for (size_t i = 0; g->level_loaded && i < lex->sprite_count; ++i) {
        const tod_world_lex_sprite *sp = &lex->sprites[i];
        bool sp_opened = sp->emlt_id >= 0 && sp->emlt_id < 512 &&
            ((g->emlt_opened[(size_t)sp->emlt_id >> 6] &
              (1ull << ((unsigned)sp->emlt_id & 63u))) != 0u);
        uint8_t want_state = sp_opened ? 1u : 0u;
        if ((sp->emlt_id >= 0 ? sp->emlt_state != want_state : sp->alt_state) ||
            sp->res_idx >= lex->res_count)
            continue;
        const tod_world_lex_res *res = &lex->resources[sp->res_idx];
        int64_t x = (int64_t)sp->x - cam_x, y = (int64_t)sp->y - cam_y;
        if (cache_safe) {
            const wv_sprite_bounds *b = &((const wv_sprite_bounds *)wv->sprite_bounds)[i];
            if (cam_x > b->max_x || (int64_t)cam_x + gw <= b->min_x ||
                cam_y > b->max_y || (int64_t)cam_y + gh <= b->min_y)
                continue;
        } else {
            int64_t mx = res->w ? (int64_t)res->w : 1024, my = res->h ? (int64_t)res->h : 1024;
            if (x < -mx || x >= gw + mx || y < -my || y >= gh + my)
                continue;
        }
        uint16_t frame = 0;
        if (sp->is_anim && res->frames > 1) {
            if (sp->loop_anim)
                frame = (uint16_t)((g->tick / 3u) % res->frames);
            else if (sp->extra > 0 && sp->extra < res->frames)
                frame = (uint16_t)sp->extra;
            else if (want_state == 1u)
                frame = (uint16_t)(res->frames - 1u);
        }
        if (sp->in_sortable) {
            if (queue && count < CAP) {
                const tod_s8_image *img = wv_get_level_frame(wv, lex, sp->res_idx, sp->pal_idx, frame);
                int32_t sx = (int32_t)x, sy = (int32_t)y;
                int32_t bl = img ? sx + img->offset_x : sx - 64;
                int32_t bt = img ? sy + img->offset_y : sy - 128;
                int32_t br = img ? bl + (int32_t)img->width : sx + 64;
                int32_t bb = img ? bt + (int32_t)img->height : sy + 32;
                queue[count] = (wv_draw_item){
                    .sort_y = sp->sort_y, .tie = (int32_t)count - CAP,
                    .screen_x = sx, .screen_y = sy,
                    .world_x = sp->x, .world_y = sp->y, .sort_group = sp->sort_group,
                    .bl = bl, .bt = bt, .br = br, .bb = bb,
                    .kind = LEX_SPRITE, .idx = (uint32_t)i, .frame = frame
                };
                ++count;
            }
        } else if (!cache_hit || dynamic_ns[i]) {
            const tod_s8_image *img = wv_get_level_frame(wv, lex, sp->res_idx, sp->pal_idx, frame);
            if (img)
                tod_canvas_blit_s8(&world, (int32_t)x, (int32_t)y, img, false, 255, 255, 255);
        }
    }

    int32_t hero_sx[TOD_GAME_PARTY] = {0}, hero_sy[TOD_GAME_PARTY] = {0};
    int32_t hero_wx[TOD_GAME_PARTY] = {0}, hero_wy[TOD_GAME_PARTY] = {0};
    bool hero_vis[TOD_GAME_PARTY] = {0};
    for (size_t hi = 0; hi < TOD_GAME_PARTY; ++hi) {
        if (!g->party[hi].alive) continue;
        int32_t wx = (int32_t)(g->party[hi].x / 65536);
        int32_t wy = (int32_t)(g->party[hi].y / 65536);
        int32_t hx = wx - cam_x;
        int32_t hy = wy - cam_y;
        if (hx >= -64 && hx < gw + 64 && hy >= -64 && hy < gh + 96) {
            hero_sx[hi] = hx; hero_sy[hi] = hy;
            hero_wx[hi] = wx; hero_wy[hi] = wy;
            hero_vis[hi] = true;
        }
    }

    if (wv->cutaway_tick_valid && g->tick > wv->cutaway_last_tick) {
        uint64_t elapsed = g->tick - wv->cutaway_last_tick;
        for (size_t i = 0; i < wv->cutaway_count; ++i)
            wv->cutaway_hold[i] = elapsed >= wv->cutaway_hold[i] ? 0 : (uint8_t)(wv->cutaway_hold[i] - elapsed);
    }
    wv->cutaway_last_tick = g->tick;
    wv->cutaway_tick_valid = true;
    memset(wv->cutaway_seen, 0, sizeof wv->cutaway_seen);

    if (count > 1) {
        qsort(queue, count, sizeof *queue, wv_draw_order);
        if (g->level_loaded)
            wv_topo_sort(wv, lex, queue, count);
    }
    for (size_t i = 0; i < count; ++i) {
        const wv_draw_item *item = &queue[i];
        int32_t x = item->screen_x, y = item->screen_y;
        if (item->kind == LEX_SPRITE) {
            const tod_world_lex_sprite *sp = &lex->sprites[item->idx];
            const tod_s8_image *img = wv_get_level_frame(wv, lex, sp->res_idx, sp->pal_idx, item->frame);
            if (img) {
                bool occludes = false;
                if (img->height >= 150 && img->rgba) {
                    int32_t sl = x + img->offset_x, st = y + img->offset_y;
                    int32_t sr = sl + (int32_t)img->width, sb = st + (int32_t)img->height;
                    for (size_t hi = 0; hi < TOD_GAME_PARTY && !occludes; ++hi) {
                        if (!hero_vis[hi])
                            continue;
                        int32_t wall_y = sp->sort_group >= 0
                            ? tod_world_lex_eval_sort_y(lex, sp->sort_group, hero_wx[hi], sp->sort_y)
                            : sp->sort_y;
                        if (hero_wy[hi] < wall_y &&
                            sr > hero_sx[hi] - 22 && sl < hero_sx[hi] + 22 &&
                            sb > hero_sy[hi] - 64 && st < hero_sy[hi] - 2) {
                            static const int8_t probe_x[3] = {-10, 0, 10};
                            static const int8_t probe_y[4] = {8, 22, 38, 52};
                            for (int py_i = 0; py_i < 4 && !occludes; ++py_i) {
                                int32_t iy = (hero_sy[hi] - probe_y[py_i]) - st;
                                if (iy < 0 || iy >= (int32_t)img->height)
                                    continue;
                                for (int px_i = 0; px_i < 3; ++px_i) {
                                    int32_t ix = (hero_sx[hi] + probe_x[px_i]) - sl;
                                    if (ix >= 0 && ix < (int32_t)img->width) {
                                        size_t off = ((size_t)iy * (size_t)img->width + (size_t)ix) * 4u;
                                        if (img->rgba[off + 3u] > 0) {
                                            occludes = true;
                                            break;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                if (wv->classic_mode) {
                    if (occludes) tod_canvas_blit_s8_alpha(&world, x, y, img, 132, 255, 255, 255);
                    else tod_canvas_blit_s8(&world, x, y, img, false, 255, 255, 255);
                } else {
                size_t k = 0;
                while (k < wv->cutaway_count && wv->cutaway_id[k] != item->idx) ++k;
                if (occludes && k == wv->cutaway_count && k < TOD_WV_MAX_CUTAWAY) {
                    wv->cutaway_id[k] = item->idx; wv->cutaway_alpha[k] = 255; wv->cutaway_hold[k] = 0; ++wv->cutaway_count;
                }
                if (k < wv->cutaway_count) {
                    if (occludes) {
                        wv->cutaway_seen[k] = 1;
                        wv->cutaway_hold[k] = 4;
                        wv->cutaway_alpha[k] = (uint8_t)(wv->cutaway_alpha[k] > 160 ? wv->cutaway_alpha[k] - 28 : 132);
                    }
                    tod_canvas_blit_s8_alpha(&world, x, y, img, wv->cutaway_alpha[k], 255, 255, 255);
                } else if (occludes) {
                    tod_canvas_blit_s8_alpha(&world, x, y, img, 132, 255, 255, 255);
                } else tod_canvas_blit_s8(&world, x, y, img, false, 255, 255, 255);
                }
            }
        } else if (item->kind == ENTRANCE) {
            wv_entrance(&world, font, g, hero, &g->entrances[item->idx], x, y);
        } else if (item->kind == PROP) {
            wv_prop(&world, font, hero, &g->props[item->idx], x, y);
        } else if (item->kind == PORTAL) {
            const tod_world_lex_portal *p = &lex->portals[item->idx];
            int32_t dx = wv->mouse_x - x, dy = wv->mouse_y - y;
            if (!wv_any_modal(wv) && g->endgame_enabled && wv_near(hero, p->x, p->y, 180) && !(wv->mouse_x >= 0 && dx * dx + dy * dy <= 36 * 36)) {
                char pbuf[64];
                snprintf(pbuf, sizeof pbuf, "%s", p->dest_level);
                wv_pill(&world, font, x, y - 10 - font->glyph_h, pbuf, (const uint8_t[]){228, 200, 128});
            }
        } else if (item->kind == LOOT) {
            const tod_game_loot *loot = &g->loot[item->idx];
            uint8_t rgb[3];
            wv_rarity_rgb(loot->rarity, rgb);
            if (loot->rarity == TOD_RARITY_NORMAL) {
                if (loot->kind == TOD_LOOT_GOLD)
                    memcpy(rgb, (const uint8_t[]){239, 193, 82}, sizeof rgb);
                else if (loot->kind == TOD_LOOT_HP_POTION)
                    memcpy(rgb, (const uint8_t[]){239, 93, 93}, sizeof rgb);
                else if (loot->kind == TOD_LOOT_KI_POTION)
                    memcpy(rgb, (const uint8_t[]){94, 143, 235}, sizeof rgb);
            }
            const tod_s8_image *limg;
            switch (loot->kind) {
            case TOD_LOOT_GOLD: limg = &wv->ui.loot_gold; break;
            case TOD_LOOT_HP_POTION: limg = &wv->ui.loot_hp; break;
            case TOD_LOOT_KI_POTION: limg = &wv->ui.loot_ki; break;
            case TOD_LOOT_ANTIDOTE: limg = &wv->ui.loot_antidote; break;
            case TOD_LOOT_RESTORATIVE: limg = &wv->ui.loot_restorative; break;
            case TOD_LOOT_BOW:
                limg = wv->ui.loot_bow.rgba ? &wv->ui.loot_bow : &wv->ui.loot_katana;
                break;
            case TOD_LOOT_ARMOR:
                limg = loot->equip_slot == TOD_SLOT_HEAD && wv->ui.loot_helm.rgba ?
                       &wv->ui.loot_helm : &wv->ui.loot_armor;
                break;
            case TOD_LOOT_COMPONENT: limg = &wv->ui.loot_component; break;
            case TOD_LOOT_WAYSTONE: limg = &wv->ui.loot_waystone; break;
            case TOD_LOOT_UBER_FRAGMENT: limg = &wv->ui.loot_uber; break;
            default: limg = &wv->ui.loot_katana; break;
            }
            if (limg && limg->rgba) {
                tod_canvas_blit_rgba(&world, x - (int32_t)limg->width / 2, y - (int32_t)limg->height / 2, limg->rgba, limg->width, limg->height, (size_t)limg->width * 4u, false, 255, 255, 255);
                if (loot->kind == TOD_LOOT_GOLD) {
                    uint32_t phase = (g->tick + item->idx * 7u) % 24u;
                    if (phase < 8u) {
                        int32_t sx = x - 3 + (int32_t)(item->idx % 7), sy = y - 2 + (int32_t)((item->idx * 3u) % 5);
                        tod_canvas_fill_rect(&world, sx - 1, sy, 3, 1, 255, 255, 240, 230);
                        tod_canvas_fill_rect(&world, sx, sy - 1, 1, 3, 255, 255, 240, 230);
                    }
                }
            } else {
                wv_diamond(&world, x, y, 4, rgb[0], rgb[1], rgb[2], 230);
            }
            if (!wv_any_modal(wv) && g->loot_highlight && !wv->alt_held) {
                char lbuf[64];
                if (loot->kind == TOD_LOOT_WAYSTONE)
                    snprintf(lbuf, sizeof lbuf, "%s (D%" PRIu32 ")", loot->name, loot->waystone_depth);
                else
                    snprintf(lbuf, sizeof lbuf, "%s", loot->name);
                wv_pill(&world, font, x, y - 8 - font->glyph_h, lbuf, rgb);
            }
        } else {
            const tod_game_hero *h = item->kind == HERO ? &g->party[item->idx] : NULL;
            const tod_game_actor *a = h ? NULL : &g->actors[item->idx];
            bool hostile = a && a->hostile, alive = h ? h->alive : a->alive;
            tod_actor_anim anim = h ? h->anim : a->anim;
            const char *name = h ? h->display_name : a->display_name;
            bool coop_seat = h && g->coop_players > 1 && item->idx < g->coop_players;
            bool elite = a && a->alive && a->elite_tier > 0;
            bool boss = elite && a->elite_tier == 2;
            const uint8_t *elite_rgb = boss ? (const uint8_t[]){242, 175, 68} :
                                              (const uint8_t[]){90, 175, 255};
            uint8_t crgb[3];
            if (h && h == hero && wv->ui.cmd_rings[wv_hero_class_idx(h->id)].rgba) {
                const tod_s8_image *ring = &wv->ui.cmd_rings[wv_hero_class_idx(h->id)];
                tod_canvas_blit_s8(&world, x - (int32_t)ring->width / 2 - ring->offset_x,
                                   y - (int32_t)ring->height / 2 - ring->offset_y, ring, false, 255, 255, 255);
            } else if (coop_seat) {
                wv_coop_rgb(item->idx, crgb);
                wv_ground_ring(&world, x, y, 15, crgb, h == hero ? 245 : 185);
            }
            if (elite)
                wv_ground_ring(&world, x, y, boss ? 20 : 16, elite_rgb, 215);
            const tod_s8_image *img;
            int32_t head = y - 28;
            if (wv_get_char_frame(wv, h ? h->id : a->id, h ? h->armor_tier : 0, h ? h->weapon_slot : 0,
                                  anim, h ? h->facing : a->facing, h ? h->anim_tick : a->anim_tick, h != NULL, &img)) {
                int32_t ax = x + (int32_t)img->offset_x - 320;
                head = y + (int32_t)img->offset_y - 240;
                uint8_t r = 255, green = 255, b = 255;
                if (a && anim == TOD_ANIM_HIT) {
                    green = b = 112;
                } else if (elite) {
                    r = boss ? 255 : 210;
                    green = boss ? 200 : 225;
                    b = boss ? 165 : 255;
                }
                if (alive && !wv->classic_mode) wv_contact_shadow(&world, x, y);
                tod_canvas_blit_shadow(&world, x, y, img, ax, head);
                tod_canvas_blit_rgba(&world, ax, head, img->rgba, img->width, img->height,
                                     (size_t)img->width * 4, false, r, green, b);
            } else {
                uint8_t r = hostile ? (anim == TOD_ANIM_HIT ? 245 : 178) : 104;
                uint8_t b = hostile ? 80 : 195;
                head = alive ? head : y - 8;
                if (alive)
                    tod_canvas_fill_rect(&world, x - 4, head, 8, 8, 228, 193, 147, 255);
                tod_canvas_fill_rect(&world, x - 9, alive ? head + 8 : head, 18, alive ? 20 : 8, r, 92, b, 255);
                tod_canvas_fill_rect(&world, x + 6, y - 7, 4, 4, 237, 199, 101, 255);
                int32_t name_y = head - 7 - font->glyph_h;
                if (coop_seat)
                    name_y -= font->glyph_h;
                else if (elite && a->affix_label[0])
                    name_y -= font->glyph_h + 7;
                wv_text(&world, font, x - tod_font_measure_text(font, name, 1) / 2, name_y, name);
            }
            const tod_status_effects *status = h ? &h->status : &a->status;
            if (status->freeze_ticks) wv_ground_ring(&world, x, y, 18, (const uint8_t[]){135, 220, 255}, 220);
            if (status->burn_ticks) tod_canvas_fill_rect(&world, x + ((g->tick & 1u) ? 9 : -12), head + 8, 4, 4, 255, 95, 25, 230);
            if (status->terror_ticks) wv_ground_ring(&world, x, head - 5, 9, (const uint8_t[]){190, 80, 240}, 220);
            if (h && status->shield_ticks) wv_ground_ring(&world, x, y - 10, 21, (const uint8_t[]){85, 230, 245}, 160);
            if (h && status->reflect_ticks) wv_ground_ring(&world, x, y - 10, 24, (const uint8_t[]){255, 205, 75}, 160);
            if (coop_seat) {
                char ptag[16];
                snprintf(ptag, sizeof ptag, "P%zu", (size_t)item->idx + 1);
                wv_text_rgba(&world, font, x - tod_font_measure_text(font, ptag, 1) / 2,
                             head - 4 - font->glyph_h, ptag, crgb[0], crgb[1], crgb[2]);
            }
            if (elite && a->affix_label[0]) {
                char label[sizeof a->affix_label];
                snprintf(label, sizeof label, "%s", a->affix_label);
                wv_pill(&world, font, x, head - (font->glyph_h + 12), label, elite_rgb);
            }
            if (g->endgame_enabled && hostile && alive && a->hp < a->max_hp)
                wv_meter(&world, x - 14, head - 5, 28, 3, a->hp, a->max_hp, 195, 43, 69);
        }
    }
    for (size_t k = 0; k < wv->cutaway_count;) {
        if (!wv->cutaway_seen[k] && !wv->cutaway_hold[k]) {
            unsigned a = wv->cutaway_alpha[k] + 28u;
            if (a >= 255u) {
                --wv->cutaway_count;
                wv->cutaway_id[k] = wv->cutaway_id[wv->cutaway_count];
                wv->cutaway_alpha[k] = wv->cutaway_alpha[wv->cutaway_count];
                wv->cutaway_seen[k] = wv->cutaway_seen[wv->cutaway_count];
                wv->cutaway_hold[k] = wv->cutaway_hold[wv->cutaway_count];
                continue;
            }
            wv->cutaway_alpha[k] = (uint8_t)a;
        }
        ++k;
    }

    for (size_t i = 0; i < TOD_GAME_MAX_PROJ; ++i) {
        const tod_game_proj *p = &g->projs[i];
        int64_t px = p->x, py = p->y;
        uint64_t cur_proj_tag = wv_proj_tag(p);
        if (interpolate && wv->prev_proj_active[i] &&
            wv->prev_proj_tag[i] == cur_proj_tag &&
            wv->prev_proj_ttl[i] == p->ttl + 1u) {
            px = wv_lerp_i64(wv->prev_proj_x[i], px, wv->interp_alpha);
            py = wv_lerp_i64(wv->prev_proj_y[i], py, wv->interp_alpha);
        }
        int64_t x = px / 65536 - cam_x, y = py / 65536 - cam_y;
        if (!p->active || x < -12 || x >= (int64_t)gw + 12 || y < -12 || y >= (int64_t)gh + 12)
            continue;
        int32_t dx = p->vx > 0 ? 1 : (p->vx < 0 ? -1 : 0);
        int32_t dy = p->vy > 0 ? 1 : (p->vy < 0 ? -1 : 0);
        int32_t ix = (int32_t)x, iy = (int32_t)y;
        if (p->element != TOD_ELEM_PHYSICAL && p->element < TOD_ELEM_COUNT) {
            static const uint8_t colors[TOD_ELEM_COUNT][3] = {{0,0,0},{255,120,20},{70,220,255},{185,150,45},{65,125,255},{180,55,225}};
            const uint8_t *rgb = colors[p->element];
            wv_diamond(&world, ix - 5 * dx, iy - 5 * dy, 3, rgb[0], rgb[1], rgb[2], 100);
            wv_diamond(&world, ix, iy, 6, rgb[0], rgb[1], rgb[2], 110);
            wv_diamond(&world, ix, iy, 3, rgb[0], rgb[1], rgb[2], 230);
            wv_diamond(&world, ix, iy, 1, 255, 255, 225, 255);
        } else if (p->from_party) {
            if (p->owner_hero < TOD_GAME_PARTY && g->party[p->owner_hero].weapon_class == TOD_WEAPON_BOW) {
                tod_canvas_fill_rect(&world, ix - 2 * dx, iy - 2 * dy, 2, 2, 165, 120, 70, 255);
                tod_canvas_fill_rect(&world, ix - dx, iy - dy, 2, 2, 165, 120, 70, 255);
                tod_canvas_fill_rect(&world, ix, iy, 2, 2, 235, 235, 245, 255);
            } else {
                tod_canvas_fill_rect(&world, ix - 4, iy - 4, 9, 9, 255, 110, 30, 85);
                tod_canvas_fill_rect(&world, ix - 2, iy - 2, 5, 5, 255, 175, 45, 195);
                tod_canvas_fill_rect(&world, ix - 1, iy - 1, 3, 3, 255, 248, 210, 255);
                tod_canvas_fill_rect(&world, ix - 2 - 5 * dx, iy - 2 - 5 * dy, 4, 4, 255, 130, 35, 110);
            }
        } else {
            tod_canvas_fill_rect(&world, ix - 4, iy - 4, 9, 9, 90, 120, 255, 85);
            tod_canvas_fill_rect(&world, ix - 2, iy - 2, 5, 5, 90, 120, 255, 195);
            tod_canvas_fill_rect(&world, ix - 1, iy - 1, 3, 3, 210, 235, 255, 255);
        }
    }

    if (g->endgame_enabled) {
        for (size_t i = 0; i < TOD_ENDGAME_DMG_POPUPS; ++i) {
            const tod_endgame_dmg_popup *p = &g->popups[i];
            if (!p->active)
                continue;
            int64_t px = (int64_t)p->x - cam_x, py = (int64_t)p->y - cam_y;
            char label[32];
            uint8_t r = 245, green = 245, b = 245;
            if (p->is_heal) {
                snprintf(label, sizeof label, "+%" PRId32, p->value);
                r = 80;
                green = 235;
                b = 140;
            } else if (p->is_crit) {
                snprintf(label, sizeof label, "CRIT -%" PRId32, p->value);
                r = 255;
                green = 205;
                b = 85;
            } else {
                snprintf(label, sizeof label, "-%" PRId32, p->value);
            }
            int32_t width = tod_font_measure_text(font, label, 1);
            int64_t left = px - width / 2;
            if (left < gw && left + width > 0 && py < gh && py + font->glyph_h > 0)
                wv_text_rgba(&world, font, (int32_t)left, (int32_t)py, label, r, green, b);
        }
    }

    wv_apply_lighting(wv, &world, g, cam_x, cam_y);
    if (!wv->classic_mode) {
        wv_update_fx(wv, g, cam_x, cam_y, gw, gh);
        wv_draw_fx(wv, &world, g, cam_x, cam_y);
    }
    if (!wv->fx_disabled && !wv->classic_mode) for (size_t i = 0; i < 24; ++i) {
        tod_wv_float_text *t = &wv->ftext[i];
        if (!t->life) continue;
        int x = (int)t->x - cam_x - tod_font_measure_text(font, t->text, 1) / 2;
        int y = (int)(t->y + t->vy * wv->interp_alpha) - cam_y;
        if (x < gw && y < gh && y + font->glyph_h > 0) {
            wv_text_rgba(&world, font, x + 1, y + 1, t->text, 0, 0, 0);
            wv_text_rgba(&world, font, x, y, t->text, t->r, t->g, t->b);
        }
    }
    if (!wv->fx_disabled && !wv->classic_mode) for (size_t i = 0; i < TOD_GAME_MAX_PROJ; ++i) {
        const tod_game_proj *p = &g->projs[i];
        if (!p->active || p->element != TOD_ELEM_LIGHTNING) continue;
        int32_t x = (int32_t)(p->x / 65536) - cam_x, y = (int32_t)(p->y / 65536) - cam_y;
        int dx = p->vx > 0 ? 1 : p->vx < 0 ? -1 : 0, dy = p->vy > 0 ? 1 : p->vy < 0 ? -1 : 0;
        for (int j = 0; j < 12; ++j) {
            int zig = (j / 4 == 1) ? 2 : (j / 4 == 2 ? -1 : 0);
int32_t bx = x - dx*j - dy*zig, by = y - dy*j + dx*zig;
for (int oy = -2; oy <= 2; ++oy) for (int ox = -2; ox <= 2; ++ox)
    wv_add_pixel(&world, bx + ox, by + oy, 35, 75, 180, 2);
for (int oy = -1; oy <= 1; ++oy) for (int ox = -1; ox <= 1; ++ox)
    wv_add_pixel(&world, bx + ox, by + oy, 70, 190, 255, 1);
wv_add_pixel(&world, bx, by, 210, 235, 255, 0);
        }
    }

    if (!wv_any_modal(wv) && !g->quests.dlg_active) {
        tod_canvas label_world = world;
        if (orig_ui && label_world.h > 120) label_world.h -= 120;
        wv_world_labels(wv, &label_world, g, cam_x, cam_y);
    }
    if (wv->transition_fade_ns && now >= wv->transition_fade_ns) {
        uint64_t elapsed_ms = (now - wv->transition_fade_ns) / 1000000u;
        if (elapsed_ms < 150u)
            tod_canvas_fill_rect(&world, 0, 0, gw, gh, 0, 0, 0, (uint8_t)(210u * (150u - elapsed_ms) / 150u));
    }
    if (orig_ui) {
        wv_orig_hud_render(wv, canvas, g);
        wv_dialogue(wv, canvas, g, canvas->h > 120 ? canvas->h - 120 : canvas->h);
        if (!wv_any_modal(wv) && !g->quests.dlg_active) wv_defeat(canvas, &wv->font, g);
        wv_draw_cursor(wv, canvas, g, cam_x, cam_y, canvas->h - 120);
        return;
    }

    char line[192];
    tod_canvas_fill_rect(&world, 0, 0, gw, 24, 14, 16, 22, 225);
    if (g->endgame_enabled) {
        char tzone[64];
        tod_endgame_terror_zone_name(&g->world_ini, g->terror_zone_idx, tzone, sizeof tzone);
        const char *difficulty = tod_difficulty_name(g->difficulty);
        snprintf(line, sizeof line, "%s | D%" PRIu32 " %s | Terror:%s | Gold:%" PRId32
                 " HP:%" PRId32 " Ki:%" PRId32 " Kills:%" PRIu32,
                 g->display_name, g->dungeon_depth, difficulty ? difficulty : "", tzone,
                 g->gold, g->health_potions, g->ki_potions, g->kills);
    } else {
        snprintf(line, sizeof line, "%s | Gold: %" PRId32 " | HP Pot(H): %" PRId32
                 " | Ki Pot(K): %" PRId32 " | Kills: %" PRIu32 " | [F1]Help [I]Inv [P]Portals",
                 g->display_name, g->gold, g->health_potions, g->ki_potions, g->kills);
    }
    wv_fit_text(font, line, gw - 16);
    wv_text(&world, font, 8, 4, line);
    wv_text_rgba(&world, font, gw - 34, 26, wv_stance_name(g), 235, 208, 142);
    if (g->selected_actor >= 0 && (size_t)g->selected_actor < g->actor_count) {
        const tod_game_actor *a = &g->actors[g->selected_actor];
        if (a->active) {
            int32_t w = gw < 256 ? gw : 256;
            wv_meter(&world, (gw - w) / 2, 26, w, 20, a->hp, a->max_hp, 157, 36, 57);
            wv_text(&world, font, (gw - tod_font_measure_text(font, a->display_name, 1)) / 2, 28, a->display_name);
        }
    }
    if (g->hardcore_dead) {
        char banner[] = "HARDCORE FALLEN - CLAN RECORDED IN LEDGER";
        const uint8_t crimson[3] = {220, 54, 84};
        wv_pill(&world, font, gw / 2, 50, banner, crimson);
    }
    for (size_t i = 0; i < 3 && i < g->msg_head; ++i)
        wv_text(&world, font, 8, gh - 52 + (int32_t)(2 - i) * (font->glyph_h + 2),
                g->messages[(g->msg_head - 1 - i) % TOD_GAME_MAX_MSGS]);

    for (int i = 0; i < TOD_GAME_PARTY; ++i) {
        const tod_coop_hud_seat *p = &hud.seat[i];
        const tod_game_hero *h = &g->party[i];
        if (p->w <= 0 || p->h <= 0)
            continue;
        tod_canvas panel = {canvas->rgba + (size_t)p->y * canvas->stride + (size_t)p->x * 4,
                            p->w, p->h, canvas->stride};
        tod_canvas_fill_rect(&panel, 0, 0, p->w, p->h, 26, 30, 42, 255);
        if (g->coop_players > 1 && i < g->coop_players) {
            uint8_t rgb[3];
            wv_coop_rgb(i, rgb);
            tod_canvas_frame_rect(&panel, 0, 0, p->w, p->h, rgb[0], rgb[1], rgb[2], 255);
            if (h == hero && p->w > 2 && p->h > 2)
                tod_canvas_frame_rect(&panel, 1, 1, p->w - 2, p->h - 2, rgb[0], rgb[1], rgb[2], 255);
            snprintf(line, sizeof line, "[P%d] %s Lv%" PRId32, i + 1, h->display_name, h->level);
        } else {
            if (h == hero)
                tod_canvas_frame_rect(&panel, 0, 0, p->w, p->h, 235, 193, 91, 255);
            snprintf(line, sizeof line, "[%d] %s Lv%" PRId32, i + 1, h->display_name, h->level);
        }
        wv_text(&panel, font, 6, 4, line);
        wv_meter(&panel, 6, 20, p->w - 12, 16, h->hp, h->max_hp, 176, 38, 63);
        snprintf(line, sizeof line, "%" PRId32 "/%" PRId32, h->hp, h->max_hp);
        wv_text(&panel, font, 9, 20, line);
        wv_meter(&panel, 6, 39, p->w - 12, 6, h->ki, h->max_ki, 53, 117, 204);
        wv_meter(&panel, 6, 48, p->w - 12, 5, h->xp, h->next_xp, 56, 170, 114);
        snprintf(line, sizeof line, "%s %" PRId32 "-%" PRId32 " | Armor %" PRId32,
                 h->is_ranged ? (h->weapon_class == TOD_WEAPON_BOW ? "Bow" : "Ranged") : "Melee",
                 h->weapon_min, h->weapon_max, h->armor_def);
        wv_text(&panel, font, 6, 58, line);
    }
    if (wv->show_options)
        wv_options_render(wv, canvas);
    else if (wv_any_modal(wv))
        wv_modal(wv, &world, g);
    else
        wv_prompt_strip(wv, canvas, g, gh);
    wv_dialogue(wv, canvas, g, gh);
    if (!wv_any_modal(wv) && !g->quests.dlg_active) wv_defeat(canvas, font, g);
    wv_draw_cursor(wv, canvas, g, cam_x, cam_y, gh);
}
