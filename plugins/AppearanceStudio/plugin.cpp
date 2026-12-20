// Imported managed appearance behavior: CabbirdAP/Kibo and CarolBcsi/Kibo,
// AGPL-3.0-only. Game state is owned by Game; Render only edits native intents.
// Appearance Studio additions (named presets, dorm random/reset, preset
// hotkeys) follow the same domain split; see README.md for the feature list.
#include "../shared/appearance_layout.hpp"
#include "runtime.hpp"
#include "world.hpp"
#include "appearance_settings.hpp"
#include "world_dorm.hpp"
#include "../shared/dorm_ownership_ipc.hpp"
#include "world_wardrobe.hpp"
#include "combined_components.hpp"
#include "plugin_metadata.hpp"
#include "cabbird/sdk/localization.hpp"
#include "cabbird/sdk/config_save_queue.hpp"
#include "cabbird/sdk/services/game_lifecycle.h"
#include "cabbird/plugin_support/feature_hotkeys.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace {
using namespace cabbird::sdk;
namespace appearance=cabbird::plugins::appearance;
using Json=nlohmann::json;
using namespace appearance::settings;
enum class Action{None,RestoreWardrobe,Refresh,Clear,Save,Load,SavePreset,OverwritePreset,DeletePreset,ApplyPreset,CancelPreset};
struct Context : AppearancePanel {
    using AppearancePanel::AppearancePanel;
    const CabbirdCoreServiceV1* core{};
    const CabbirdUiServiceV1* ui{};
    const CabbirdIl2CppServiceV2* il2cpp{};
    const CabbirdUnityMethodHookServiceV1* hooks{};
    const CabbirdGameLifecycleServiceV1* lifecycle{};
    const CabbirdConfigServiceV1* config{};
    const CabbirdSchedulerServiceV1* scheduler{};
    const CabbirdStorageServiceV1* storage{};
    const CabbirdIpcServiceV1* ipc{};
    ConfigSaveQueue save;
    cabbird::plugins::FeatureHotkeys hotkeys;
    CabbirdGenerationHandleV1 cleanup{},ownership_endpoint{};
    std::mutex mutex;
    Settings settings,saved;
    std::array<std::uint32_t,kKeys.size()> effective=Settings{}.values;
    std::array<std::string,kKeys.size()> errors,feature_diagnostics;
    std::string action_error,last_diagnostic,pending_export,pending_import,record_path,runtime_error;
    std::array<char,128> record_file_input{};
    std::atomic<Action> action{Action::None};
    std::atomic_bool busy{},game_clean{true};
    appearance::Il2cpp runtime;
    std::array<std::uint32_t,kKeys.size()> applied=Settings{}.values;
    bool initialized{},selections_loaded{},migrationPending{};
    std::uint64_t next_tick{};
    // Appearance presets. pendingPreset, preset_name_arg, preset_error and
    // preset_notice are guarded by mutex; the atomics are read by Render.
    struct PendingPreset{int index{-1};int stage{};std::array<std::uint32_t,kKeys.size()> backupValues{};std::string backupRecords;};
    PendingPreset pendingPreset;
    std::array<bool,5> disable_failed{}; // Game only: a stage-1 switch-off was refused
    std::string preset_name_arg,preset_error,preset_notice;
    std::array<char,128> preset_name_input{};
    std::atomic<int> preset_target{-1};
    std::atomic_bool preset_applying{},preset_clear_input{};
};
CabbirdStatusV1 Failure(std::uint32_t code=CABBIRD_STATUS_V1_UNAVAILABLE){return {code,0,{}};}
void Log(Context& c,std::string_view error)noexcept{try{if(c.core&&c.core->log&&!error.empty())c.core->log(c.core->user,CABBIRD_CORE_LOG_LEVEL_V1_WARNING,StringView("AppearanceStudio: "+std::string(error)));}catch(...){}}
void Diagnostic(Context& c,std::string_view error)noexcept{try{if(!error.empty()&&error!=c.last_diagnostic){c.last_diagnostic=error;Log(c,error);}}catch(...){}}
struct OwnershipCall { Context* context; std::uint32_t item; cabbird::plugins::dorm_ownership::Response response{}; };
CabbirdStatusV1 CABBIRD_CALL OwnershipGame(void* raw,const CabbirdIl2CppApiV2* api) noexcept {
    auto& call=*static_cast<OwnershipCall*>(raw); auto& c=*call.context;
    try {
        if(!api)return Failure();
        appearance::Il2cpp::Borrow borrow(c.runtime,*api);
        c.game_clean.store(false);
        std::string error;
        if(!appearance::world_dorm::Initialize(c.runtime,error)){Diagnostic(c,error);return Ok();}
        const auto owned=appearance::world_dorm::AuthenticOwnership(call.item);
        call.response={owned.has_value()?1u:0u,owned.value_or(false)?1u:0u};
        return Ok();
    } catch(const std::exception& e){Diagnostic(c,e.what());return Failure();}
    catch(...){return Failure(CABBIRD_STATUS_V1_FAILED);}
}
CabbirdStatusV1 CABBIRD_CALL OwnershipRequest(void* raw,const CabbirdIpcRequestContextV1*,
    CabbirdByteSpanV1 request,CabbirdMutableByteSpanV1 response,std::size_t* size) noexcept {
    if(size)*size=0;
    try {
        namespace ownership=cabbird::plugins::dorm_ownership;
        if(!size||!request.data||request.size!=sizeof(ownership::Request)||!response.data||response.size<sizeof(ownership::Response))
            return Failure(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
        ownership::Request input{};std::memcpy(&input,request.data,sizeof(input));
        if(!input.item)return Failure(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
        auto& c=*static_cast<Context*>(raw);OwnershipCall call{&c,input.item};
        const auto status=c.running.load()?c.il2cpp->with_runtime_v2(c.il2cpp->user,OwnershipGame,&call):Ok();
        if(!Succeeded(status))return status;
        std::memcpy(response.data,&call.response,sizeof(call.response));*size=sizeof(call.response);return Ok();
    }catch(...){return Failure(CABBIRD_STATUS_V1_FAILED);}
}
void RecordError(Context& c)noexcept{try{std::scoped_lock lock(c.mutex);c.action_error=c.text.Text("error.record-file","Cannot read or write the record file");}catch(...){}}
void PersistLocked(Context& c){if(c.settings!=c.saved&&c.save.Queue(Encode(c.settings).dump()))c.saved=c.settings;}
void CABBIRD_CALL RecordIo(void* raw,CabbirdGenerationHandleV1)noexcept{
    auto& c=*static_cast<Context*>(raw);
    try{
        std::string file,output;{std::scoped_lock lock(c.mutex);file=c.record_path;output=std::move(c.pending_export);}
        CabbirdStatusV1 status{};
        if(!output.empty())status=c.storage->write_atomic(c.storage->user,StringView(file),{reinterpret_cast<const std::uint8_t*>(output.data()),output.size()});
        else{
            std::size_t size{};status=c.storage->read(c.storage->user,StringView(file),{nullptr,0},&size);
            if(Succeeded(status)&&size>0&&size<=1024*1024){
                std::string input(size,'\0');status=c.storage->read(c.storage->user,StringView(file),{reinterpret_cast<std::uint8_t*>(input.data()),input.size()},&size);
                if(Succeeded(status)&&size<=input.size()){input.resize(size);std::scoped_lock lock(c.mutex);c.pending_import=std::move(input);}
            }else if(Succeeded(status))status=Failure(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
        }
        if(!Succeeded(status)){if(status.message.data)Log(c,{status.message.data,status.message.size});RecordError(c);}
    }catch(...){Log(c,"Appearance record file operation failed");RecordError(c);}
    c.busy.store(false);
}
void ScheduleRecords(Context& c){
    {std::scoped_lock lock(c.mutex);c.record_path=c.settings.file;}
    CabbirdGenerationHandleV1 task{};c.busy.store(true);
    if(!Succeeded(c.scheduler->schedule(c.scheduler->user,0,RecordIo,&c,&task))){c.busy.store(false);std::scoped_lock lock(c.mutex);c.action_error=c.text.Text("error.record-file","Cannot read or write the record file");}
}
std::string TrimPresetName(std::string_view value){
    const auto space=[](char ch){return ch==' '||ch=='\t'||ch=='\r'||ch=='\n';};
    while(!value.empty()&&space(value.front()))value.remove_prefix(1);
    while(!value.empty()&&space(value.back()))value.remove_suffix(1);
    return std::string(value);
}
void PresetNotice(Context& c,std::string_view key,std::string_view fallback,std::string_view name){
    const std::string_view arguments[]{name};
    c.preset_notice=c.text.Format(key,fallback,arguments);
}
// Game thread only, called with the action already taken off c.action.
// Preset edits are plain config operations; applying a preset only arms the
// two-stage swap handled at the top of GameTick, so every write to native
// state still goes through the regular feature loop.
bool PresetAction(Context& c,Action action){
    std::scoped_lock lock(c.mutex);
    if(action==Action::SavePreset){
        if(c.pendingPreset.stage!=0)return true;
        const auto name=TrimPresetName(c.preset_name_arg);
        c.preset_error.clear();
        if(name.empty()||name.size()>kMaxPresetName||name.find('\0')!=std::string::npos){
            c.preset_error=c.text.Text("preset.name-invalid","Enter a preset name (up to 40 characters)");
            return true;
        }
        Preset snapshot{name,c.settings.values,c.settings.records};
        const auto existing=std::find_if(c.settings.presets.begin(),c.settings.presets.end(),[&](const Preset& preset){return preset.name==name;});
        if(existing!=c.settings.presets.end()){
            if(!(*existing==snapshot)){*existing=std::move(snapshot);PersistLocked(c);}
            PresetNotice(c,"preset.updated","Updated preset: {0}",name);
        }else{
            if(c.settings.presets.size()>=kMaxPresets){c.preset_error=c.text.Text("preset.full","Preset limit reached (12); delete one first");return true;}
            if(PresetBytes(c.settings.presets)+snapshot.records.size()>kMaxPresetBytes){c.preset_error=c.text.Text("preset.too-large","The preset record is too large to save");return true;}
            c.settings.presets.push_back(std::move(snapshot));PersistLocked(c);
            PresetNotice(c,"preset.saved","Saved preset: {0}",name);
        }
        c.preset_clear_input.store(true,std::memory_order_release);
        return true;
    }
    if(action==Action::OverwritePreset){
        if(c.pendingPreset.stage!=0)return true;
        const auto index=c.preset_target.load();
        if(index<0||static_cast<std::size_t>(index)>=c.settings.presets.size())return true;
        auto& preset=c.settings.presets[static_cast<std::size_t>(index)];
        if(preset.values!=c.settings.values||preset.records!=c.settings.records){
            if(c.settings.records.size()>kMaxPresetRecords){c.preset_error=c.text.Text("preset.too-large","The preset record is too large to save");return true;}
            const auto growth=c.settings.records.size()>preset.records.size()?c.settings.records.size()-preset.records.size():0;
            if(PresetBytes(c.settings.presets)+growth>kMaxPresetBytes){c.preset_error=c.text.Text("preset.too-large","The preset record is too large to save");return true;}
            preset.values=c.settings.values;preset.records=c.settings.records;PersistLocked(c);
        }
        c.preset_error.clear();PresetNotice(c,"preset.updated","Updated preset: {0}",preset.name);
        return true;
    }
    if(action==Action::DeletePreset){
        if(c.pendingPreset.stage!=0)return true;
        const auto index=c.preset_target.load();
        if(index<0||static_cast<std::size_t>(index)>=c.settings.presets.size())return true;
        const auto name=c.settings.presets[static_cast<std::size_t>(index)].name;
        c.settings.presets.erase(c.settings.presets.begin()+index);PersistLocked(c);
        c.preset_error.clear();PresetNotice(c,"preset.deleted","Deleted preset: {0}",name);
        return true;
    }
    if(action==Action::ApplyPreset){
        if(c.pendingPreset.stage!=0)return true;
        const auto index=c.preset_target.load();
        if(index<0||static_cast<std::size_t>(index)>=c.settings.presets.size())return true;
        c.pendingPreset={index,1,c.settings.values,c.settings.records};
        c.disable_failed.fill(false);
        c.preset_error.clear();c.preset_notice.clear();
        c.preset_applying.store(true,std::memory_order_release);
        c.next_tick=0;
        return true;
    }
    if(action==Action::CancelPreset){
        if(c.pendingPreset.stage==0)return true;
        if(c.pendingPreset.stage==2){
            // Stage 2 already swapped settings but has not reloaded the native
            // selections yet: put the saved look back exactly as it was.
            c.settings.values=c.pendingPreset.backupValues;c.settings.records=c.pendingPreset.backupRecords;
            c.effective=c.pendingPreset.backupValues;c.selections_loaded=false;
        }else c.effective=c.settings.values;
        c.pendingPreset={};c.disable_failed.fill(false);c.preset_applying.store(false,std::memory_order_release);
        c.preset_error.clear();c.preset_notice=c.text.Text("preset.cancelled","Preset application cancelled");
        c.next_tick=0;
        return true;
    }
    return true;
}
CabbirdStatusV1 CABBIRD_CALL GameTick(void* raw,const CabbirdIl2CppApiV2* api)noexcept{
    auto& c=*static_cast<Context*>(raw);
    try{
        if(!api)return Failure();appearance::Il2cpp::Borrow borrow(c.runtime,*api);
        c.game_clean.store(false);
        std::string detail;
        if(!c.initialized){
            if(!appearance::world::Initialize(c.runtime,detail)){
                Diagnostic(c,detail);
                const auto defaults=Settings{}.values;
                std::scoped_lock lock(c.mutex);
                for(std::size_t i=0;i<kKeys.size();++i)
                    if(c.settings.values[i]!=defaults[i])c.errors[i]=c.text.Text("error.feature","This setting is unavailable in the current game state");
                if(c.action.exchange(Action::None)!=Action::None)c.action_error=c.text.Text("error.operation","This operation is unavailable in the current game state");
                return Failure();
            }
            c.initialized=true;
        }
        // Two-stage preset application. Stage 1 only zeroes the effective
        // switches of the selection-backed features (see Update); once the
        // regular loop below has disabled them, stage 2 swaps the stored
        // settings and lets the same loop reload the selections and re-enable
        // everything from the preset.
        {
            std::scoped_lock lock(c.mutex);
            if(c.pendingPreset.stage==1){
                // A selection-backed feature refused to switch off; stop here
                // instead of waiting for it forever.
                bool blocked=false;
                for(std::size_t i=0;i<5;++i)if(c.disable_failed[i])blocked=true;
                if(blocked){
                    c.effective=c.settings.values;c.pendingPreset={};c.disable_failed.fill(false);
                    c.preset_error=c.text.Text("preset.blocked","A current appearance feature could not be switched off; try again in a moment");
                    c.preset_applying.store(false,std::memory_order_release);
                }else if(c.applied[0]==0&&c.applied[1]==0&&c.applied[2]==0&&c.applied[3]==0&&c.applied[4]==0){
                    const auto index=static_cast<std::size_t>(c.pendingPreset.index);
                    if(c.pendingPreset.index<0||index>=c.settings.presets.size()){
                        c.effective=c.settings.values;c.pendingPreset={};
                        c.preset_error=c.text.Text("preset.invalid","The preset is no longer available");
                        c.preset_applying.store(false,std::memory_order_release);
                    }else{
                        const auto& preset=c.settings.presets[index];
                        c.settings.values=preset.values;c.settings.records=preset.records;c.effective=preset.values;
                        c.selections_loaded=false;c.pendingPreset.stage=2;
                    }
                }
            }
        }
        Settings desired;std::string imported;
        {std::scoped_lock lock(c.mutex);desired=c.settings;desired.values=c.effective;imported=std::move(c.pending_import);}
        if(!c.selections_loaded){
            if(!appearance::world::LoadSelections(desired.records,detail)){
                Diagnostic(c,detail);
                bool rolled_back=false;
                {
                    std::scoped_lock lock(c.mutex);
                    if(c.pendingPreset.stage==2){
                        c.settings.values=c.pendingPreset.backupValues;c.settings.records=c.pendingPreset.backupRecords;
                        c.effective=c.pendingPreset.backupValues;c.pendingPreset={};c.next_tick=0;
                        c.preset_error=c.text.Text("preset.invalid","The preset record is invalid or incompatible; the previous settings were kept");
                        c.preset_applying.store(false,std::memory_order_release);
                        rolled_back=true;
                    }
                }
                // Retry on the next tick with the previous selections instead of
                // stranding the whole appearance loop on a bad user preset.
                if(rolled_back)return Ok();
                return Failure();
            }
            c.selections_loaded=true;
            {
                std::scoped_lock lock(c.mutex);
                if(c.pendingPreset.stage==2){
                    const auto index=static_cast<std::size_t>(c.pendingPreset.index);
                    const auto name=index<c.settings.presets.size()?c.settings.presets[index].name:std::string{};
                    c.pendingPreset={};c.preset_error.clear();
                    c.preset_applying.store(false,std::memory_order_release);
                    if(!name.empty())PresetNotice(c,"preset.applied","Applied preset: {0}",name);
                }
            }
        }
        if(!appearance::MethodHook::RefreshAll(c.runtime,detail)){
            Diagnostic(c,detail);std::scoped_lock lock(c.mutex);c.runtime_error=c.text.Text("error.hook-coverage","Reload this plugin to restore its method hooks");return Failure();
        }
        {std::scoped_lock lock(c.mutex);c.runtime_error.clear();}
        if(!imported.empty()){
            if(!appearance::world::ImportSkinRecords(imported,detail)){Diagnostic(c,detail);std::scoped_lock lock(c.mutex);c.action_error=c.text.Text("error.record-data","The record file is invalid or incompatible");}
            else{
                const auto document=Json::parse(imported);const auto& flags=document.at("unlocks");
                std::scoped_lock lock(c.mutex);
                c.settings.values[0]=flags.at("playerDress").get<bool>();c.settings.values[1]=flags.at("heroSkins").get<bool>();c.settings.values[2]=flags.at("petSkins").get<bool>();c.settings.values[3]=flags.at("dormSkins").get<bool>();
                c.next_tick=0;c.action_error.clear();
            }
        }
        // Configure trial attributes before enabling local records.
        constexpr std::array<std::size_t,11> order{5,6,7,8,9,10,0,1,2,3,4};
        for(const auto i:order){
            if(c.applied[i]==desired.values[i])continue;
            if(appearance::world::Set(kKeys[i],desired.values[i],detail)){
                c.applied[i]=desired.values[i];if(i<5)c.disable_failed[i]=false;std::scoped_lock lock(c.mutex);c.errors[i].clear();
            }else{
                Diagnostic(c,detail);std::scoped_lock lock(c.mutex);
                c.errors[i]=c.text.Text("error.feature","This setting is unavailable in the current game state");
                if(i<5&&desired.values[i]==0)c.disable_failed[i]=true;
                // Keep the requested value so the next Game tick retries after readiness or cleanup recovers.
            }
        }
        const auto action=c.action.exchange(Action::None);
        if(action!=Action::None){std::scoped_lock lock(c.mutex);c.action_error.clear();}
        bool succeeded=true;
        if(action==Action::RestoreWardrobe)succeeded=appearance::world::Action("restoreWardrobe",detail);
        else if(action==Action::Refresh)succeeded=appearance::world::Action("refreshHeroes",detail);
        else if(action==Action::Clear)succeeded=appearance::world::Action("clearLocalSkins",detail);
        else if(action==Action::Save){
            std::string output;succeeded=appearance::world::ExportSkinRecords(output,detail);
            if(succeeded){{std::scoped_lock lock(c.mutex);c.pending_export=std::move(output);}ScheduleRecords(c);}
        }else if(action==Action::Load)ScheduleRecords(c);
        else if(action==Action::SavePreset||action==Action::OverwritePreset||action==Action::DeletePreset||action==Action::ApplyPreset||action==Action::CancelPreset)succeeded=PresetAction(c,action);
        if(action!=Action::None&&!succeeded){
            Diagnostic(c,detail);
            std::scoped_lock lock(c.mutex);c.action_error=c.text.Text("error.operation","This operation is unavailable in the current game state");
        }
        appearance::world::Tick();
        for(std::size_t i=0;i<kKeys.size();++i)if(c.applied[i]&&!IsTrialSetting(i)){
            const auto reason=appearance::world::Reason(kKeys[i]);
            if(reason!=c.feature_diagnostics[i]){c.feature_diagnostics[i]=reason;Log(c,reason);}
            if(c.applied[i]==desired.values[i]){std::scoped_lock lock(c.mutex);c.errors[i]=reason.empty()?std::string{}:c.text.Text("error.feature","This setting is unavailable in the current game state");}
        }
        const auto records=appearance::world::SaveSelections();
        {std::scoped_lock lock(c.mutex);c.settings.records=records;PersistLocked(c);}
        return Ok();
    }catch(const std::exception& e){Diagnostic(c,e.what());return Failure(CABBIRD_STATUS_V1_FAILED);}
    catch(...){Diagnostic(c,"Appearance Game callback failed");return Failure(CABBIRD_STATUS_V1_FAILED);}
}
CabbirdStatusV1 CABBIRD_CALL CleanupGame(void* raw,const CabbirdIl2CppApiV2* api)noexcept{
    auto& c=*static_cast<Context*>(raw);
    try{
        appearance::Il2cpp::Borrow borrow(c.runtime,*api);
        const auto records=c.initialized?appearance::world::SaveSelections():std::string{};
        {std::scoped_lock lock(c.mutex);if(c.selections_loaded)c.settings.records=records;PersistLocked(c);}
        std::string error,dorm_error;
        const bool stopped=appearance::world::Stop(error);
        const bool dorm_stopped=appearance::world_dorm::Stop(dorm_error);
        if(!stopped||!dorm_stopped){Log(c,error);Log(c,dorm_error);return Failure(CABBIRD_STATUS_V1_FAILED);}
        c.initialized=false;c.game_clean.store(true);return Ok();
    }catch(...){return Failure(CABBIRD_STATUS_V1_FAILED);}
}
CabbirdStatusV1 CABBIRD_CALL Cleanup(void* raw)noexcept{
    auto& c=*static_cast<Context*>(raw);c.running.store(false);c.action.store(Action::None);
    const bool released=c.hotkeys.ReleaseHolds();
    // A later component may fail before the first Game call. No runtime
    // lease is needed to clean an untouched component on activation rollback.
    if(c.navigation&&c.game_clean.load())return released?Ok():Failure(CABBIRD_STATUS_V1_FAILED);
    const auto status=c.il2cpp->with_runtime_v2(c.il2cpp->user,CleanupGame,&c);
    return Succeeded(status)&&!released?Failure(CABBIRD_STATUS_V1_FAILED):status;
}
void CABBIRD_CALL Update(void* raw,double)noexcept{
    auto& c=*static_cast<Context*>(raw);if(!c.running.load())return;
    try {
        {
            std::scoped_lock lock(c.mutex);
            c.effective=c.settings.values;
            // Stage 1 of a preset application: request the selection-backed
            // native features to switch off before their selections are swapped.
            if(c.pendingPreset.stage==1)for(std::size_t i=0;i<5;++i)c.effective[i]=0;
        }
        // Input runs every Game callback, including when all feature toggles are off.
        static_cast<void>(c.hotkeys.Update());
        const auto now=GetTickCount64();if(now<c.next_tick)return;c.next_tick=now+150;
        static_cast<void>(c.il2cpp->with_runtime_v2(c.il2cpp->user,GameTick,&c));
    }catch(...){Log(c,"Appearance update callback failed");}
}

// Render domain. Queues dorm selection intents for the next Game tick; the
// native application still happens inside world_dorm's own tick.
void RandomizeDorm(){
    const auto rows=appearance::world_dorm::ReadOptions();
    if(rows.empty())return;
    auto state=GetTickCount64()^static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&rows));
    for(const auto& row:rows){
        if(row.options.empty())continue;
        // Prefer a different look than the one already selected when possible.
        std::vector<std::size_t> candidates;
        for(std::size_t i=0;i<row.options.size();++i)if(row.options[i].item!=row.selected)candidates.push_back(i);
        if(candidates.empty())candidates.push_back(0);
        state^=state<<13;state^=state>>7;state^=state<<17;
        appearance::world_dorm::Select(row.hero,row.options[candidates[state%candidates.size()]].item);
    }
}
void ResetDorm(){
    for(const auto& row:appearance::world_dorm::ReadOptions())appearance::world_dorm::Select(row.hero,0);
}
// Render domain: reads the locked settings snapshot and only stores intents.
void DrawPresets(Context& c){
    using cabbird::plugins::appearance_ui::Wrapped;
    std::scoped_lock lock(c.mutex);
    if(c.preset_clear_input.exchange(false,std::memory_order_acq_rel))c.preset_name_input.fill(0);
    Wrapped(c.ui,StringView(c.text.Text("preset.hint","Save the current switches, dorm picks and local records as a named look, then switch between looks with one click")));
    (void)c.ui->input_text(c.ui->user,StringView(cabbird::plugins::appearance_ui::Field(c.ui,c.text.Text("preset.name","Preset name"),"##appearance-preset-name")),c.preset_name_input.data(),c.preset_name_input.size(),0);
    const bool applying=c.preset_applying.load(std::memory_order_acquire);
    if(c.ui->button_enabled(c.ui->user,StringView(c.text.Text("preset.save","Save current look")),0,0,!applying&&c.preset_name_input[0]!=0)){
        c.preset_name_arg=c.preset_name_input.data();
        c.action.store(Action::SavePreset);
    }
    if(applying){
        Wrapped(c.ui,StringView(c.text.Text("preset.applying","Applying preset...")));
        if(c.ui->button_enabled(c.ui->user,StringView(c.text.Text("preset.cancel","Cancel")),0,0,1))c.action.store(Action::CancelPreset);
    }
    if(!c.preset_error.empty())Wrapped(c.ui,StringView(c.preset_error));
    else if(!c.preset_notice.empty())Wrapped(c.ui,StringView(c.preset_notice));
    c.ui->separator(c.ui->user);
    if(c.settings.presets.empty()){
        Wrapped(c.ui,StringView(c.text.Text("preset.empty","No saved presets yet: enter a name above and save the current look")));
        return;
    }
    const auto line=[&](std::size_t index,const char* key,const char* fallback,Action action){
        const auto caption=c.text.Label(key,fallback,"appearance-preset-"+std::string(key)+"-"+std::to_string(index));
        if(!c.ui->button_enabled(c.ui->user,StringView(caption),0,0,!applying))return;
        c.preset_target.store(static_cast<int>(index));
        c.action.store(action);
    };
    for(std::size_t i=0;i<c.settings.presets.size();++i){
        Wrapped(c.ui,StringView(c.settings.presets[i].name));
        line(i,"preset.apply","Apply",Action::ApplyPreset);
        if(c.ui->same_line)c.ui->same_line(c.ui->user,0,-1);
        line(i,"preset.overwrite","Overwrite",Action::OverwritePreset);
        if(c.ui->same_line)c.ui->same_line(c.ui->user,0,-1);
        line(i,"preset.delete","Delete",Action::DeletePreset);
        c.ui->separator(c.ui->user);
    }
}
void CABBIRD_CALL Draw(void* raw,const CabbirdUiServiceV1*)noexcept{
    auto& c=*static_cast<Context*>(raw);
    try{
        CabbirdWindowStateV1 state{sizeof(state)};
        if(!c.window.id||!Succeeded(c.windows->state(c.windows->user,c.window,&state))||!state.open){c.hotkeys.CancelCapture();return;}
        int visible{};if(!Succeeded(c.windows->begin(c.windows->user,c.window,0,&visible))){c.hotkeys.CancelCapture();return;}
        struct End{Context& c;~End(){c.windows->end(c.windows->user,c.window);}}end{c};if(!visible){c.hotkeys.CancelCapture();return;}
        if(!c.DrawNavigation(c.ui)){c.hotkeys.CancelCapture();return;}
        c.hotkeys.DrawTabbed(c.ui, c.text.Text("tab.features", "Features"), [&] {
            std::scoped_lock lock(c.mutex);
            if(!c.runtime_error.empty())cabbird::plugins::appearance_ui::Wrapped(c.ui,StringView(c.runtime_error));
            for(std::size_t i=0;i<kKeys.size();++i){
                const auto label=c.text.Text(kLabelKeys[i],kLabels[i]);
                if(IsTrialSetting(i)){if(c.ui->input_uint32(c.ui->user,StringView(label),&c.settings.values[i],1,5))c.errors[i].clear();c.settings.values[i]=std::clamp(c.settings.values[i],kMinimum[i],kMaximum[i]);}
                else{int value=c.settings.values[i]!=0;if(c.ui->checkbox(c.ui->user,StringView(label),&value))c.errors[i].clear();c.settings.values[i]=value;}
                if(!c.errors[i].empty())cabbird::plugins::appearance_ui::Wrapped(c.ui,StringView(c.errors[i]));
            }
            c.ui->separator(c.ui->user);
            const auto dorm_rows=appearance::world_dorm::ReadOptions();
            for(const auto& row:dorm_rows){
                cabbird::plugins::appearance_ui::Wrapped(c.ui,StringView(row.label.empty()?std::to_string(row.hero):row.label));
                for(const auto& option:row.options){
                    const auto name=option.item==0?c.text.Text("dorm.default","Default"):option.item==UINT32_MAX?c.text.Text("dorm.normal","Normal outfit"):option.label;
                    const auto label=name+"##dorm-"+std::to_string(row.hero)+'-'+std::to_string(option.item);
                    const int clicked=c.ui->button_selected
                        ?c.ui->button_selected(c.ui->user,StringView(label),0,0,row.selected==option.item,1)
                        :c.ui->button(c.ui->user,StringView(label),0,0);
                    if(clicked)appearance::world_dorm::Select(row.hero,option.item);
                }
            }
            const bool has_dorm=!dorm_rows.empty();
            if(c.ui->button_enabled(c.ui->user,StringView(c.text.Text("dorm.random","Randomize dorm looks")),0,0,has_dorm))RandomizeDorm();
            if(c.ui->same_line)c.ui->same_line(c.ui->user,0,-1);
            if(c.ui->button_enabled(c.ui->user,StringView(c.text.Text("dorm.reset-all","Reset all dorm looks")),0,0,has_dorm))ResetDorm();
            if(!has_dorm)cabbird::plugins::appearance_ui::Wrapped(c.ui,StringView(c.text.Text("dorm.random-hint","Enable Dorm backgrounds above and enter the dorm to list heroes and roll or reset their looks")));
            const auto button=[&](std::string_view key,std::string_view fallback,Action action){if(c.ui->button_enabled(c.ui->user,StringView(c.text.Text(key,fallback)),0,0,!c.busy.load()&&((action!=Action::Save&&action!=Action::Load)||c.record_file_input[0])))c.action.store(action);};
            button("restore","Restore wardrobe",Action::RestoreWardrobe);button("refresh","Refresh characters",Action::Refresh);button("clear","Clear local records",Action::Clear);
            if(c.ui->input_text(c.ui->user,StringView(cabbird::plugins::appearance_ui::Field(c.ui,c.text.Text("record-file","Record file"),"##appearance-record-file")),c.record_file_input.data(),c.record_file_input.size(),0)&&c.record_file_input[0])c.settings.file=c.record_file_input.data();
            button("save","Export records",Action::Save);button("load","Import records",Action::Load);
            if(!c.action_error.empty())cabbird::plugins::appearance_ui::Wrapped(c.ui,StringView(c.action_error));
            PersistLocked(c);
        }, c.text.Text("tab.presets", "Presets"), [&] { DrawPresets(c); });
    }catch(...){try{c.hotkeys.CancelCapture();}catch(...){}Log(c,"Appearance Render callback failed");}
}
CabbirdStatusV1 LoadInternal(const CabbirdHostApiV1* host,void** output,AppearanceNavigation* shared)noexcept{
    if(!host||!output)return Failure(CABBIRD_STATUS_V1_INVALID_ARGUMENT);*output=nullptr;
    try{
        auto c=std::make_unique<Context>(host,shared);const Host services(host);
        c->core=services.Query<CabbirdCoreServiceV1>(CABBIRD_CORE_SERVICE_V1_ID).get();c->ui=services.Query<CabbirdUiServiceV1>(CABBIRD_UI_SERVICE_V1_ID).get();c->windows=services.Query<CabbirdWindowServiceV1>(CABBIRD_WINDOW_SERVICE_V1_ID).get();
        c->il2cpp=services.Query<CabbirdIl2CppServiceV2>(CABBIRD_IL2CPP_SERVICE_V2_ID,2).get();c->hooks=services.Query<CabbirdUnityMethodHookServiceV1>(CABBIRD_UNITY_METHOD_HOOK_SERVICE_V1_ID).get();
        c->lifecycle=services.Query<CabbirdGameLifecycleServiceV1>(CABBIRD_GAME_LIFECYCLE_SERVICE_V1_ID).get();c->config=services.Query<CabbirdConfigServiceV1>(CABBIRD_CONFIG_SERVICE_V1_ID).get();
        c->scheduler=services.Query<CabbirdSchedulerServiceV1>(CABBIRD_SCHEDULER_SERVICE_V1_ID).get();c->storage=services.Query<CabbirdStorageServiceV1>(CABBIRD_STORAGE_SERVICE_V1_ID).get();
        if(!shared){
            c->ipc=services.Query<CabbirdIpcServiceV1>(CABBIRD_IPC_SERVICE_V1_ID).get();
            if(!c->ipc||c->ipc->struct_size<sizeof(*c->ipc)||!c->ipc->register_endpoint||!c->ipc->unregister_endpoint)return Failure();
        }
        if(!c->core||!c->ui||c->ui->struct_size<sizeof(*c->ui)||!c->ui->checkbox||!c->ui->button_enabled||!c->ui->input_uint32||!c->ui->input_text||!c->ui->separator||!c->ui->text||!c->ui->button||
           !c->windows||c->windows->struct_size<sizeof(*c->windows)||!c->windows->register_window||!c->windows->state||!c->windows->begin||!c->windows->end||!c->windows->release_window||
           !c->il2cpp||c->il2cpp->struct_size<sizeof(*c->il2cpp)||!c->il2cpp->with_runtime_v2||!c->il2cpp->release_handles||
           !c->hooks||c->hooks->struct_size<sizeof(*c->hooks)||!c->hooks->create||!c->hooks->release||!c->hooks->refresh||!c->hooks->begin_callback||!c->hooks->end_callback||!c->hooks->with_runtime||
           !c->lifecycle||c->lifecycle->struct_size<sizeof(*c->lifecycle)||!c->lifecycle->register_stop_cleanup||!c->lifecycle->unregister_stop_cleanup||
           !c->config||c->config->struct_size<sizeof(*c->config)||!c->config->register_schema||!c->config->read||!c->config->write_atomic||
           !c->scheduler||c->scheduler->struct_size<sizeof(*c->scheduler)||!c->scheduler->schedule||!c->storage||c->storage->struct_size<sizeof(*c->storage)||!c->storage->read||!c->storage->write_atomic)return Failure();
        if(shared&&(!c->windows->set_open||!c->ui->button_selected||!c->ui->same_line||
            !c->ui->text_wrapped||!c->ui->slider_float))return Failure();
        const auto profile=LoadProfile(services,"compatibility.profile.json",{"ap","GameAssembly.dll","il2cpp","appearance-dorm-v1"});
        if(!profile){Log(*c,"load: compatibility profile rejected: "+profile.error());return Failure(CABBIRD_STATUS_V1_FAILED);}
        std::map<std::string,int,std::less<>> compatibility;
        for(const auto* key:{"dormSceneAck","dormExcludeCommand1","dormExcludeCommand2","dormDefaultLoading"})compatibility.emplace(key,profile.value().Value(key,65536,1));
        c->runtime.Configure(c->il2cpp,c->hooks,std::move(compatibility));
        const auto schema=Schema().dump();CabbirdGenerationHandleV1 registration{};
        auto status=c->config->register_schema(c->config->user,StringView(kConfigId),kConfigVersion,{reinterpret_cast<const std::uint8_t*>(schema.data()),schema.size()},&registration);
        if(!Succeeded(status)){Log(*c,"load: config schema registration failed: "+std::to_string(status.code));return status;}
        c->save.Bind(host,c->config,kConfigId,kConfigVersion);
        std::uint32_t version{};std::size_t size{};status=c->config->read(c->config->user,StringView(kConfigId),&version,{nullptr,0},&size);
        if(status.code!=CABBIRD_STATUS_V1_NOT_FOUND){
            if(!Succeeded(status)||version<1||version>kConfigVersion||!size||size>1024*1024){Log(*c,"load: stored settings header is invalid");return Failure(CABBIRD_STATUS_V1_FAILED);}
            std::string source(size,'\0');status=c->config->read(c->config->user,StringView(kConfigId),&version,{reinterpret_cast<std::uint8_t*>(source.data()),source.size()},&size);
            if(!Succeeded(status)||version<1||version>kConfigVersion||size>source.size()){Log(*c,"load: stored settings could not be read");return Failure(CABBIRD_STATUS_V1_FAILED);}
            source.resize(size);
            try{c->settings=Decode(Json::parse(source),version);}
            catch(const std::exception& e){Log(*c,std::string("load: stored settings were rejected: ")+e.what());return Failure(CABBIRD_STATUS_V1_FAILED);}
        }
        c->saved=c->settings;
        c->effective=c->settings.values;std::memcpy(c->record_file_input.data(),c->settings.file.data(),c->settings.file.size());
        auto* state=c.get();std::vector<cabbird::plugins::FeatureHotkeys::Entry> entries;
        for(const std::size_t i:{0u,1u,2u,3u,4u,8u,9u,10u}) {
            entries.push_back({std::string("appearance.")+kLabelKeys[i],kLabelKeys[i],kLabels[i],
                [state,i]{std::scoped_lock lock(state->mutex);return state->settings.values[i]!=0;},
                [state,i](bool value,bool transient){std::scoped_lock lock(state->mutex);if(state->pendingPreset.stage!=0)return;state->effective[i]=value;if(!transient){state->settings.values[i]=value;state->errors[i].clear();PersistLocked(*state);}if(state->effective[i]!=state->applied[i])state->next_tick=0;}, {}, {}});
        }
        struct HotAction{const char* key;const char* fallback;Action action;};
        for(const auto& item:std::array<HotAction,5>{{{"restore","Restore wardrobe",Action::RestoreWardrobe},{"refresh","Refresh characters",Action::Refresh},{"clear","Clear local records",Action::Clear},{"save","Export records",Action::Save},{"load","Import records",Action::Load}}}) {
            entries.push_back({std::string("appearance.")+item.key,item.key,item.fallback,{}, {},[state,action=item.action]{std::scoped_lock lock(state->mutex);if(!state->busy.load()&&state->pendingPreset.stage==0){state->action.store(action);state->next_tick=0;}},{}});
        }
        // Hotkeys for the first four saved presets, in list order.
        for(std::size_t slot=0;slot<4;++slot){
            const auto number=std::to_string(slot+1);
            entries.push_back({std::string("appearance.preset")+number,"preset.hotkey"+number,"Apply preset "+number,{}, {},[state,slot]{
                std::scoped_lock lock(state->mutex);
                if(state->busy.load()||state->pendingPreset.stage!=0||slot>=state->settings.presets.size())return;
                state->preset_target.store(static_cast<int>(slot));
                state->action.store(Action::ApplyPreset);
                state->next_tick=0;
            },{}});
        }
        status=c->hotkeys.Bind(host,c->text,std::move(entries));
        if(!Succeeded(status)){Log(*c,"load: feature hotkeys could not be bound: "+std::to_string(status.code));return status;}
        if(version&&version<kConfigVersion){
            if(shared)c->migrationPending=true;
            else if(!c->save.Queue(Encode(c->settings).dump())){Log(*c,"load: settings migration could not be queued");return Failure(CABBIRD_STATUS_V1_FAILED);}
        }
        *output=c.release();return Ok();
    }catch(...){return Failure(CABBIRD_STATUS_V1_FAILED);}
}
CabbirdStatusV1 CABBIRD_CALL Load(const CabbirdHostApiV1* host,void** output)noexcept{return LoadInternal(host,output,nullptr);}
CabbirdStatusV1 CABBIRD_CALL Stop(void*,std::uint32_t)noexcept;
CabbirdStatusV1 CABBIRD_CALL Start(void* raw)noexcept{
    auto& c=*static_cast<Context*>(raw);
    const auto abortStart=[&]{if(!c.navigation)static_cast<void>(Stop(&c,0));};
    try{
        auto status=c.lifecycle->register_stop_cleanup(c.lifecycle->user,Cleanup,&c,&c.cleanup);if(!Succeeded(status)){if(c.cleanup.id)abortStart();return status;}
        if(!c.navigation){
            const auto endpoint=cabbird::plugins::dorm_ownership::Descriptor();
            status=c.ipc->register_endpoint(c.ipc->user,&endpoint,OwnershipRequest,&c,&c.ownership_endpoint);
            if(!Succeeded(status)){abortStart();return status;}
        }
        const auto title=c.text.Text("window.title","Appearance Studio");CabbirdWindowSpecV1 spec{};spec.struct_size=sizeof(spec);spec.id=StringView("appearance-studio");spec.title=StringView(title);spec.initial_width=460;spec.initial_height=700;spec.minimum_width=340;spec.minimum_height=380;spec.maximum_width=1400;spec.maximum_height=1600;spec.default_open=1;
        status=c.RegisterWindow(AppearancePage::Main,spec);if(Succeeded(status))c.running.store(true);else abortStart();return status;
    }catch(...){abortStart();return Failure(CABBIRD_STATUS_V1_FAILED);}
}
CabbirdStatusV1 CABBIRD_CALL Stop(void* raw,std::uint32_t)noexcept{
    auto& c=*static_cast<Context*>(raw);if(!c.BeginStop())return Ok();
    try{
        // Lifecycle Stop cannot enter IL2CPP; registered Game cleanup owns restoration.
        const auto cleaned=c.game_clean.load()?Ok():Failure(CABBIRD_STATUS_V1_FAILED);
        {std::scoped_lock lock(c.mutex);PersistLocked(c);}const bool saved=c.save.Flush();
        CabbirdStatusV1 result=cleaned;
        const auto retain=[&](CabbirdStatusV1 status){if(!Succeeded(status)&&status.code!=CABBIRD_STATUS_V1_NOT_FOUND){if(Succeeded(result))result=status;return false;}return true;};
        // Keep the provider discoverable until all synthetic state is restored.
        if(Succeeded(cleaned)&&c.ownership_endpoint.id&&retain(c.ipc->unregister_endpoint(c.ipc->user,c.ownership_endpoint)))c.ownership_endpoint={};
        if(Succeeded(cleaned)&&!c.ownership_endpoint.id&&c.cleanup.id&&retain(c.lifecycle->unregister_stop_cleanup(c.lifecycle->user,c.cleanup)))c.cleanup={};
        if(c.window.id&&retain(c.windows->release_window(c.windows->user,c.window)))c.window={};
        const bool hotkeys=c.hotkeys.Stop();
        return !Succeeded(result)?result:hotkeys&&saved?Ok():Failure(CABBIRD_STATUS_V1_FAILED);
    }catch(...){return Failure(CABBIRD_STATUS_V1_FAILED);}
}
void CABBIRD_CALL Unload(void* raw)noexcept{try{delete static_cast<Context*>(raw);}catch(...){}}
}
#ifdef CABBIRD_COMBINED_APPEARANCE
CabbirdStatusV1 AppearanceComponentLoad(const CabbirdHostApiV1* host,void** output,AppearanceNavigation& navigation) noexcept{return LoadInternal(host,output,&navigation);}
bool QueueAppearanceMigration(void* raw){
    auto& c=*static_cast<Context*>(raw);
    return !c.migrationPending||c.save.Queue(Encode(c.settings).dump());
}
std::optional<bool> AppearanceAuthenticOwnership(void* raw,const CabbirdIl2CppApiV2& api,std::uint32_t item){
    auto& c=*static_cast<Context*>(raw);
    if(!c.running.load()||!item)return {};
    OwnershipCall call{&c,item};
    if(!Succeeded(OwnershipGame(&call,&api))||!call.response.handled)return {};
    return call.response.owned!=0;
}
CabbirdStatusV1 CABBIRD_CALL AppearanceComponentEntry(CabbirdPluginDescriptorV1* descriptor){
#else
CABBIRD_SDK_EXPORT CabbirdStatusV1 CABBIRD_CALL CabbirdPluginEntryV1(CabbirdPluginDescriptorV1* descriptor){
#endif
    if(!descriptor||descriptor->struct_size<sizeof(*descriptor)||descriptor->api_major!=CABBIRD_PLUGIN_API_V1_MAJOR)return Failure(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    *descriptor={sizeof(*descriptor),CABBIRD_PLUGIN_API_V1_MAJOR,CABBIRD_PLUGIN_API_V1_MINOR,StringView(plugin_metadata::id),StringView(plugin_metadata::name),StringView(plugin_metadata::author),StringView(plugin_metadata::version),Load,Start,Stop,Unload,Update,Draw};return Ok();
}
