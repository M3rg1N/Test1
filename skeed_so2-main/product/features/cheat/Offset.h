#pragma once

#include <cstdint>

namespace Offsets
{
	// Standoff 2 v1.2.0 ARM64. dump.cs SHA-256 56BBC3A0716CFDC476BFB7AB12A1CC0FA8BB0351DA83B52156909139AEF8B290
	// Нативные поля из libunity.so SHA-256 AF66433A38D81003D5B59523FADA99678669032AA9CC9C8C3A7F2071A4E59ED5
	// Поля из dump.cs, ABI из il2cpp.h. RVA слотов TypeInfo из script.json / ScriptMetadata.
	// libunity.so + RVA указывает на слот. До инициализации в нём может быть токен метаданных.
	// Unresolved запрещено использовать в адресной арифметике. Нулевое смещение допустимо.
	constexpr uintptr_t Unresolved = static_cast<uintptr_t>(-1);

	namespace TypeInfo
	{
		constexpr uintptr_t ClientWorld       = 0xD048D30; // yjf
		constexpr uintptr_t ObjectRegistry    = 0xD0489D0; // xvb
		constexpr uintptr_t ObjectStorage     = 0xD0446C0; // nfh
		constexpr uintptr_t NetObjectBase     = 0xD048068; // wjm
		constexpr uintptr_t Player            = 0xD040748; // cxw
		constexpr uintptr_t PlayerTransforms  = 0xD047E70; // wag
		constexpr uintptr_t PlayerModel       = 0xD046F90; // txc
		constexpr uintptr_t PlayerStats       = 0xD048BB0; // ydk
		constexpr uintptr_t PlayerVisibility  = 0xD048558; // xdz
		constexpr uintptr_t PlayerRotation    = 0xD040C40; // dsj
		constexpr uintptr_t PlayerWeapon      = 0xD0403B0; // cjs
		constexpr uintptr_t WeaponInstance    = 0xD047550; // uun
		constexpr uintptr_t WeaponProvider    = 0xD046860; // srx : osj (weaponDefinitionProvider)
		constexpr uintptr_t WeaponDefinition  = Unresolved; // WeaponDefinition — нет отдельной записи
		constexpr uintptr_t GunParameters     = 0xD0351D8; // GunParameters
		constexpr uintptr_t CharacterBindings = 0xD0313F0; // CharacterBindings
		constexpr uintptr_t BonesDictionary   = 0xD030D08; // BonesDictionary
		constexpr uintptr_t HitBoxCollider    = Unresolved; // HitBoxCollider — нет отдельной записи
		constexpr uintptr_t PlayerBindings    = Unresolved; // PlayerBindings — нет отдельной записи
		constexpr uintptr_t Grenade           = 0xD046DF0; // tqt
		constexpr uintptr_t GrenadeCollision  = Unresolved; // jpd — нет отдельной записи
		constexpr uintptr_t Bomb              = 0xD0492C8; // zid
		constexpr uintptr_t WeaponDrop        = 0xD0495E0; // zuv
		constexpr uintptr_t Ragdoll           = 0xD043920; // kzt
		constexpr uintptr_t Actor             = 0xD047FB8; // wgb
		constexpr uintptr_t Transport         = 0xD041DB8; // goa
		constexpr uintptr_t InputManager      = 0xD041E38; // gqn
		constexpr uintptr_t InputCommand      = 0xD045798; // pwe
		constexpr uintptr_t CameraComponent   = 0xD043CB8; // lnx (содержит dsj и два Transform)
		constexpr uintptr_t CameraController  = Unresolved; // fyx — абстрактный класс без записи
		constexpr uintptr_t GameCamera        = 0xD044180; // mij_TypeInfo, RVA слота класса. mij : fyx, ygu
		constexpr uintptr_t WeaponIds         = 0xD03E830; // WeaponIds
		constexpr uintptr_t WorldSnapshot     = 0xD0455B8; // pou
		constexpr uintptr_t Navigation        = 0xD041588; // ffx
		constexpr uintptr_t MovementState     = 0xD042638; // hyr
		constexpr uintptr_t Untouchable       = 0xD03F680; // ago (ссылка в UntouchableStatusComponent)
		constexpr uintptr_t GlobalOptions     = 0xD034CF8; // GlobalOptions
		constexpr uintptr_t RootLifetimeScope = Unresolved; // RootLifetimeScope — оба одноимённых класса без записи
		constexpr uintptr_t ModePlant         = 0xD032A08; // DefuseConfiguration (кандидат по режиму Defuse)
		constexpr uintptr_t ModeRankedDefuse  = 0xD03AC68; // RankedDefuseConfiguration
		constexpr uintptr_t ModeTDM           = 0xD03D1E8; // TeamDeathmatchConfiguration
		constexpr uintptr_t ModeDuel          = 0xD032ED8; // DuelConfiguration
		constexpr uintptr_t ModeRankedDuel    = 0xD03AC78; // RankedDuelConfiguration
	}

	namespace Il2CppSingleton_
	{
		constexpr uintptr_t Parent       = 0x58; // Il2CppClass._1.parent
		constexpr uintptr_t StaticFields = 0xB8; // Il2CppClass.static_fields
	}

	namespace World_
	{
		constexpr uintptr_t Options     = 0x18; // yjf.lmut : ClientWorldOptions
		constexpr uintptr_t InputHolder = 0x28; // yjf.xhrp : mku → mku.nssj +0x10 (ips)
		constexpr uintptr_t Snapshots   = 0x30; // yjf.dfda : zyf
		constexpr uintptr_t Registry    = 0x40; // yjf.ozzw : xvb
		constexpr uintptr_t Tick        = 0x6C; // yjf.snez.TickId : uint (тик встроенного снимка)
		constexpr uintptr_t Transport   = 0xC0; // yjf.hvgy : ogd → реализация goa
	}

	namespace Registry_
	{
		constexpr uintptr_t World   = 0x20; // xvb.oirc : xao
		constexpr uintptr_t Storage = 0x30; // xvb.adny : nfh
	}

	namespace Storage_
	{
		constexpr uintptr_t SortedList = 0x18; // nfh.zjgn : xzy<ibo>
		constexpr uintptr_t TypeDict   = 0x28; // nfh.ledj : Dictionary<Type, vwu<ibo>>
	}

	namespace SortedList_
	{
		constexpr uintptr_t Array = 0x10; // xzy<ibo>.ornb → массив, элементы с +0x20, шаг 8
		constexpr uintptr_t Count = 0x18; // xzy<ibo>.uoym
	}

	namespace NetObject_
	{
		constexpr uintptr_t NetId   = 0x10; // wjm.cnyv : NetObjectId
		constexpr uintptr_t World   = 0x18; // wjm.ilkg : xao
		constexpr uintptr_t Systems = 0x20; // wjm.oivr : klb
		constexpr uintptr_t Parts   = 0x28; // wjm.ughc : mof
		constexpr uintptr_t IsLocal = 0x44; // wjm.rwau : bool (назначение по прежней раскладке)
	}

	namespace NetObjectId_
	{
		constexpr uintptr_t Id         = 0x00; // NetObjectId._id : uint
		constexpr uintptr_t OwnerId    = 0x04; // NetObjectId.OwnerId : byte
		constexpr uintptr_t TypeId     = 0x05; // NetObjectId.TypeId : NetObjectTypeId
		constexpr uintptr_t InstanceId = 0x06; // NetObjectId.InstanceId : ushort
	}

	namespace Player_
	{
		constexpr uintptr_t Config     = 0x58; // cxw.bwcx : emw
		constexpr uintptr_t Transforms = 0x68; // cxw.nqzt : bpf
		constexpr uintptr_t Stats      = 0x70; // cxw.tole : ydk
		constexpr uintptr_t CameraRefs = 0x78; // cxw.zlwp : fvn
		constexpr uintptr_t AliveState = Unresolved; // cxw.fjia +0x80 теперь syr (ThirdPerson / FirstPerson)
		constexpr uintptr_t Visibility = 0x88; // cxw.lgtl : xdz
		constexpr uintptr_t Team       = 0x90; // cxw.reew : byte (назначение по типу и порядку полей)
	}

	namespace PlayerTransforms_
	{
		constexpr uintptr_t RootTransform  = 0x28; // wag.woqf : Transform
		constexpr uintptr_t ModelTransform = 0x30; // wag.cmbq : Transform (роль второго Transform требует проверки)
		constexpr uintptr_t Bindings       = 0x38; // wag.ijnb : PlayerBindings
		constexpr uintptr_t CharController = 0x40; // wag.ogym : CharacterController
		constexpr uintptr_t Capsule        = 0x48; // wag.uejx : CapsuleCollider
		constexpr uintptr_t Trigger        = 0x50; // wag.abvi : Trigger
	}

	namespace PlayerBindings_
	{
		constexpr uintptr_t CameraPlaceholder = 0x30; // PlayerBindings.CameraPlaceholder : Transform
	}

	namespace PlayerModel_
	{
		constexpr uintptr_t ModelGO         = 0x10; // txc.bnln : GameObject
		constexpr uintptr_t HitBoxColliders = 0x18; // txc.hkwy : HitBoxCollider[]
		constexpr uintptr_t ModelRoot       = 0x20; // txc.niij : Transform
		constexpr uintptr_t Animator        = 0x28; // txc.tftu : Animator
		constexpr uintptr_t CharBindings    = 0x30; // txc.zdff : CharacterBindings
		constexpr uintptr_t CharView        = 0x38; // txc.faqq : hvt
	}

	namespace CharacterBindings_
	{
		constexpr uintptr_t BonesDictionary = 0x20; // CharacterBindings._bones : BonesDictionary
		constexpr uintptr_t BodyRenderer    = 0x38; // CharacterBindings.CharacterRenderer : SkinnedMeshRenderer
		constexpr uintptr_t ArmsRenderer    = 0x40; // CharacterBindings.ArmsRenderer : SkinnedMeshRenderer
		constexpr uintptr_t GlovesRenderer  = 0x48; // CharacterBindings.GlovesRenderer : SkinnedMeshRenderer
		constexpr uintptr_t InvulnMaterial  = 0x50; // CharacterBindings.UntouchableMaterial : Material
		constexpr uintptr_t OutlineMaterial = 0x58; // CharacterBindings.OutlineMaterial : Material
	}

	namespace BonesDictionary_
	{
		constexpr uintptr_t Dict           = 0x10; // SerializableDictionaryBase.m_dict
		constexpr uintptr_t Keys           = 0x18; // m_keys
		constexpr uintptr_t Values         = 0x20; // m_values
		constexpr uintptr_t Entries        = 0x18; // Dictionary._entries
		constexpr uintptr_t Count          = 0x20; // Dictionary._count
		constexpr int       EntrySize      = 24; // Entry<int, Transform> с выравниванием указателя
		constexpr uintptr_t EntryKey       = 0x08; // Entry.key : HumanBodyBones
		constexpr uintptr_t EntryValue     = 0x10; // Entry.value : Transform
		constexpr uintptr_t EntriesDataOff = 0x20; // Il2CppArray.m_Items
	}

	namespace Dictionary_
	{
		constexpr uintptr_t Entries = 0x18; // Dictionary._entries
		constexpr uintptr_t Count   = 0x20; // Dictionary._count
	}

	namespace InputCommand_
	{
		constexpr uintptr_t AimAngles = 0x20; // pwe.msxj (Nullable<Vector2>), hasValue +0x1C, value +0x20
	}

	namespace PlayerRotation_
	{
		constexpr uintptr_t Aim  = 0x10; // dsj.yagk : Quaternion (порядок по старой таблице)
		constexpr uintptr_t Body = 0x20; // dsj.dxrv : Quaternion (порядок по старой таблице)
	}

	namespace Obstruction_
	{
		constexpr uintptr_t CullingTypeInfo = 0xD0447B0; // nis_TypeInfo
		constexpr uintptr_t SetTypeInfo     = 0xD040C20; // drv_TypeInfo
		constexpr uintptr_t CullingSet      = 0x10; // nis.whwa : bor → drv
		constexpr uintptr_t SetBuffer       = 0x10; // drv.cmfq.m_Buffer
		constexpr uintptr_t SetLength       = 0x18; // drv.cmfq.m_Length
		constexpr uint32_t  BoxStride       = 0x7C; // sizeof(ObstructionBox)
		constexpr uint32_t  BoxCenter       = 0x40; // ObstructionBox._center
		constexpr uint32_t  BoxExtents      = 0x4C; // ObstructionBox._extents
		constexpr uint32_t  BoxRight        = 0x58; // ObstructionBox._right
	}

	namespace HumanBone
	{
		constexpr int Hips = 0, LUpperLeg = 1, RUpperLeg = 2, LLowerLeg = 3, RLowerLeg = 4;
		constexpr int LFoot = 5, RFoot = 6, Spine = 7, Chest = 8, Neck = 9, Head = 10;
		constexpr int LShoulder = 11, RShoulder = 12, LUpperArm = 13, RUpperArm = 14;
		constexpr int LLowerArm = 15, RLowerArm = 16, LHand = 17, RHand = 18;
		constexpr int LToes = 19, RToes = 20, UpperChest = 54;
	}

	namespace HitBoxCollider_
	{
		constexpr uintptr_t Bone            = 0x20; // HitBoxCollider._hitBox.bone : HumanBodyBones
		constexpr uintptr_t LossPenetration = 0x24; // HitBoxCollider._hitBox.lossPenetrationPower : int
		constexpr uintptr_t Collider        = 0x28; // HitBoxCollider.exnk : Collider
		constexpr uintptr_t Owner           = 0x38; // HitBoxCollider.qskg : zyg
	}

	namespace Stats_
	{
		constexpr uintptr_t Values = 0x10; // ydk.lwse : ushort (6 × ushort)
		constexpr uintptr_t Helmet = 0x1C; // ydk.vhis : bool (роль флага требует проверки)
	}

	namespace Untouchable_
	{
		constexpr uintptr_t IsUntouchable = 0x10; // ago.mzqz : bool (кандидат, также sxck и yunv)
	}

	namespace Visibility_
	{
		constexpr uintptr_t Flags   = 0x10; // xdz.rrsc : bool (начало группы флагов)
	}

	namespace Actor_
	{
		constexpr uintptr_t ActorId = 0x13; // wgb.peio : byte
		constexpr uintptr_t Name    = 0x18; // wgb.vbtz : string (строка актёра, содержимое требует проверки)
		constexpr uintptr_t IsBot   = Unresolved; // wgb.azfk +0x20, gwqv +0x21, srnr +0x30 — роль не установлена
	}

	namespace Transport_
	{
		constexpr uintptr_t LocalActor = 0xB0; // goa.kptg : axp
	}

	namespace CameraController_
	{
		constexpr uintptr_t Transform = 0x18; // fyx.tmeg : Transform
		constexpr uintptr_t Camera    = 0x20; // fyx.zjpr : Camera
	}

	namespace CameraComponent_
	{
		constexpr uintptr_t Rotation    = 0x38; // lnx.xdjm : dsj
		constexpr uintptr_t HolderTrans = 0x50; // lnx.ovrt : Transform (роль по порядку)
		constexpr uintptr_t CameraTrans = 0x58; // lnx.utde : Transform (роль по порядку)
	}

	namespace Rotation_
	{
		constexpr uintptr_t LookQuat = 0x10; // dsj.yagk : Quaternion (порядок по старой таблице)
		constexpr uintptr_t BodyQuat = 0x20; // dsj.dxrv : Quaternion (порядок по старой таблице)
	}

	namespace Camera_
	{
		constexpr uintptr_t NativePtr    = 0x10; // UnityEngine.Object.m_CachedPtr
		constexpr uintptr_t MatrixOffset = 0xF0; // Camera: projection * worldToCamera, RVA 0x603BE08. Обновляется при вызове
	}

	namespace NetParts_
	{
		constexpr uintptr_t Container  = 0x20; // wjm.oivr : klb
		constexpr uintptr_t PartArrays = 0x10; // klb.vjfx : yul[], далее массивы с шагом 8
		constexpr uintptr_t GameCamera = Unresolved; // klb.etwl +0x40: Dictionary<Type, yul>. mij наследует fyx, прямого поля камеры нет
	}

	namespace Klass_
	{
		constexpr uintptr_t StaticFields = 0xB8; // Il2CppClass.static_fields
		constexpr uintptr_t Namespace    = 0x18; // Il2CppClass._1.namespaze
		constexpr uintptr_t Parent       = 0x58; // Il2CppClass._1.parent
		constexpr uintptr_t Name         = 0x10; // Il2CppClass._1.name
	}

	namespace SnapshotRing_
	{
		constexpr uintptr_t Ring = 0x10; // zyf.joem : jyj<pou>
	}

	namespace WorldSnapshot_
	{
		constexpr uintptr_t Tick   = 0x18; // pou.nmzq : uint (кандидат, также zhwm +0x20)
		constexpr uintptr_t Actors = 0x28; // pou.ffhx : vwu<axp>
	}

	namespace ActorInfo_
	{
		constexpr uintptr_t Id        = 0x13; // wgb.peio : byte
		constexpr uintptr_t AccountId = 0x18; // wgb.vbtz : string (назначение строки требует проверки)
		constexpr uintptr_t Payloads  = 0x28; // wgb.mucg : List<oze>
	}

	namespace ActorCard_
	{
		constexpr uintptr_t String1 = 0x18; // rev.qkle : string
		constexpr uintptr_t String2 = 0x20; // rev.whwp : string (есть также cfia +0x28)
	}

	namespace Components_
	{
		constexpr uintptr_t Holder = 0x28; // wjm.ughc : mof
		constexpr uintptr_t Array  = 0x20; // mof.cjqd : cmp[]
	}

	namespace GameCamera_
	{
		constexpr uintptr_t Transform = 0x18; // fyx.tmeg : Transform
		constexpr uintptr_t Camera    = 0x20; // fyx.zjpr : Camera
	}

	namespace Visibility_
	{
		constexpr uintptr_t Center  = 0x18; // xdz.bciq.m_Center : Vector3
		constexpr uintptr_t Extents = 0x24; // xdz.bciq.m_Extents : Vector3
	}

	namespace Weapon_
	{
		constexpr uintptr_t Slots           = 0x18; // cjs.chsy : rrb
		constexpr uintptr_t WeaponList      = 0x20; // cjs.ifej : wxr (список srj в ocpu +0x28)
		constexpr uintptr_t CtxOwnerId      = 0x30; // cjs.uabf.Owner : NetObjectId
		constexpr uintptr_t CtxTeam         = 0x40; // cjs.uabf.Team : byte
		constexpr uintptr_t CtxHitTransform = 0x48; // cjs.uabf.HitTransform : Transform
		constexpr uintptr_t CtxAccuracyMult = 0x70; // cjs.uabf.AccuracyContext.AccuracyMult : float
		constexpr uintptr_t CtxAccuracyAdd  = 0x74; // cjs.uabf.AccuracyContext.AccuracyAdditive : float
		constexpr uintptr_t CtxRecoilMult   = 0x78; // cjs.uabf.RecoilContext.RecoilMult : float
		constexpr uintptr_t ActiveWeapon    = 0x80; // cjs.uabf.ActiveWeapon : uun
		constexpr uintptr_t WeaponState     = 0x88; // cjs.uabf.WeaponState : State<WeaponState>
		constexpr uintptr_t AimState        = 0x94; // cjs.uabf.AimState : State<epu>
	}

	namespace WeaponInstance_
	{
		constexpr uintptr_t WeaponId      = 0x10; // uun.aiyc : WeaponId
		constexpr uintptr_t MetaData      = 0x18; // uun.ggjn : WeaponMetaData
		constexpr uintptr_t SkinId        = 0x1C; // uun.ggjn.SkinId : int
		constexpr uintptr_t CharmId       = 0x20; // uun.ggjn.CharmId : int
		constexpr uintptr_t SkinPatternId = 0xC8; // uun.ggjn.SkinPatternId : int
	}

	namespace WeaponDefinition_
	{
		constexpr uintptr_t WeaponId   = 0x18; // WeaponDefinition.WeaponId : WeaponId
		constexpr uintptr_t Name       = 0x20; // WeaponDefinition.Name : string
		constexpr uintptr_t Parameters = 0x38; // WeaponDefinition.WeaponParameters : WeaponParameters
	}

	namespace GunParameters_
	{
		constexpr uintptr_t RecoilControl    = 0x2C; // GunParameters.RecoilControl : float
		constexpr uintptr_t AccurateRange    = 0x30; // GunParameters.AccurateRange : float
		constexpr uintptr_t Capacity         = 0x38; // GunParameters.Capacity : ushort
		constexpr uintptr_t MagazineCapacity = 0x3A; // GunParameters.MagazineCapacity : byte
		constexpr uintptr_t ReloadDuration   = 0x3C; // GunParameters.ReloadDuration : float
		constexpr uintptr_t Rate             = 0x4C; // GunParameters.Rate : short
		constexpr uintptr_t Distance         = 0x50; // GunParameters.Distance : float
		constexpr uintptr_t Damage           = 0x60; // GunParameters.Damage : WeaponDamage
		constexpr uintptr_t Recoil           = 0x68; // GunParameters.RecoilParameters : RecoilParameters
		constexpr uintptr_t Accuracy         = 0x70; // GunParameters.AccuracyParameters : AccuracyParameters
	}

	namespace WeaponDamage_
	{
		constexpr uintptr_t Head           = 0x10; // WeaponDamage.HeadDamage : short
		constexpr uintptr_t ChestAndArms   = 0x12; // WeaponDamage.ChestAndArmsDamage : short
		constexpr uintptr_t Stomach        = 0x14; // WeaponDamage.StomachDamage : short
		constexpr uintptr_t Legs           = 0x16; // WeaponDamage.LegsDamage : short
		constexpr uintptr_t PenetrationPwr = 0x2C; // WeaponDamage.PenetrationPower : int
		constexpr uintptr_t ArmorPen       = 0x30; // WeaponDamage.ArmorPenetration : int
	}

	namespace InputManager_
	{
		constexpr uintptr_t Axes    = 0x18; // gqn.afdd : xzy<gqn.InputEntry<AxisInput>>
		constexpr uintptr_t Buttons = 0x20; // gqn.gcoo : xzy<gqn.InputEntry<ButtonInput>>
	}

	namespace Grenade_
	{
		constexpr uintptr_t TransformPart = 0x58; // tqt.yngm : ymr
		constexpr uintptr_t Info          = 0x68; // tqt.kidi : geu
	}

	namespace GrenadeInfo_
	{
		constexpr uintptr_t ThrowerNetId = 0x10; // geu.vkcu : NetObjectId
		constexpr uintptr_t Time         = 0x18; // geu.bhof : float
		constexpr uintptr_t WeaponId     = 0x1C; // geu.hezq : WeaponId
	}

	namespace GrenadeCollision_
	{
		constexpr uintptr_t Info      = 0x58; // jpd.kzmc : xqs
		constexpr uintptr_t Transform = 0x60; // jpd.qwxn : ztw → ztw.mckx +0x18
	}

	namespace Bomb_
	{
		constexpr uintptr_t State = 0x58; // zid.tjot : vwi
	}

	namespace BombState_
	{
		constexpr uintptr_t PlanterId  = 0x10; // vwi.irqs : NetObjectId
		constexpr uintptr_t IsPlanted  = 0x24; // vwi.ghkk : bool (кандидат по порядку)
		constexpr uintptr_t IsDefusing = 0x25; // vwi.mevv : bool (кандидат по порядку)
		constexpr uintptr_t DefuserId  = 0x28; // vwi.schg : NetObjectId
		constexpr uintptr_t Position   = 0x30; // vwi.xzsr : Vector3
	}

	namespace WeaponDrop_
	{
		constexpr uintptr_t Physics    = 0x58; // zuv.upmf : kyt
		constexpr uintptr_t View       = 0x60; // zuv.amxq : scs
		constexpr uintptr_t Data       = 0x68; // zuv.gkjb : jby → jby.qkyi : WeaponId +0x48
		constexpr uintptr_t Visibility = 0x70; // zuv.mhum : xdz
	}

	namespace GlobalOptions_
	{
		constexpr uintptr_t GameId       = 0x18; // GlobalOptions.GameId : string
		constexpr uintptr_t IP           = 0x20; // GlobalOptions.IP : string
		constexpr uintptr_t Port         = 0x28; // GlobalOptions.Port : int
		constexpr uintptr_t GameMode     = 0x30; // GlobalOptions.GameMode : string
		constexpr uintptr_t Region       = 0x38; // GlobalOptions.Region : string
		constexpr uintptr_t LevelId      = 0x40; // GlobalOptions.LevelId : string
		constexpr uintptr_t IsPublicGame = 0x48; // GlobalOptions.IsPublicGame : bool
		constexpr uintptr_t IsRankedGame = 0x49; // GlobalOptions.IsRankedGame : bool
	}

	namespace Navigation_
	{
		constexpr uintptr_t Transforms    = 0x30; // ffx.bgit : bpf
		constexpr uintptr_t Config        = 0x38; // ffx.hdue : rei
		constexpr uintptr_t CharCtrl      = 0x48; // ffx.ywcl : CharacterController
		constexpr uintptr_t MovementState = 0x50; // ffx.etnw : hyr
	}

	namespace MovementState_
	{
		constexpr uintptr_t Pos1      = 0x10; // hyr.invt : Vector3
		constexpr uintptr_t Pos2      = 0x1C; // hyr.olhe : Vector3
		constexpr uintptr_t Pos3      = 0x28; // hyr.uisp : Vector3
		constexpr uintptr_t OnGround  = 0x54; // hyr.pofz : bool (кандидат по порядку)
		constexpr uintptr_t Crouching = 0x55; // hyr.vlrk : bool (кандидат по порядку)
	}

	// TransformHandle.pTransformData = native Transform + 0x28 (адрес пары Matrix/Index). RVA 0x5927C10.
	namespace TransformBone_
	{
		constexpr uintptr_t TransObj = 0x10; // Transform → Object.m_CachedPtr (il2cpp.h:172560, dump.cs:878068)
		constexpr uintptr_t Matrix   = 0x28; // От нативного Transform: указатель на иерархию, RVA 0x5AFBD50, 0x5B000F8
		constexpr uintptr_t Index    = 0x30; // uint32_t от нативного Transform, RVA 0x5B00124. TransformHandle.id берётся из +0x08
	}

	namespace TransformMatrix_
	{
		constexpr uintptr_t List    = 0x18; // От Matrix: указатель на записи TRS с шагом 0x30, RVA 0x5B00128–0x5B00138
		constexpr uintptr_t Indices = 0x20; // От Matrix: указатель на int32_t индексы родителей, RVA 0x5B00130–0x5B0013C
	}

	namespace Transform_
	{
		constexpr uintptr_t Internal1 = Unresolved; // База чтения не задана. Обращений к Transform_ в проекте нет
		constexpr uintptr_t Internal2 = Unresolved; // Второй переход по указателю не описан в il2cpp.h
		constexpr uintptr_t Position  = 0x00; // От начала записи TRS (List + Index * 0x30): localPosition.xyz, RVA 0x5B03A08
	}
}
