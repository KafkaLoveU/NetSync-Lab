// Copyright Epic Games, Inc. All Rights Reserved.

#include "NetSyncLabCharacter.h"
#include "Engine/LocalPlayer.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "GameFramework/Controller.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputActionValue.h"
#include "NetSyncLab.h"
#include "Combat/AttackComponent.h"
#include "Engine/World.h"
#include "Rewind/RewindSubsystem.h"

ANetSyncLabCharacter::ANetSyncLabCharacter()
{
	// Set size for collision capsule
	GetCapsuleComponent()->InitCapsuleSize(42.f, 96.0f);
		
	// Don't rotate when the controller rotates. Let that just affect the camera.
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	// Configure character movement
	GetCharacterMovement()->bOrientRotationToMovement = true;
	GetCharacterMovement()->RotationRate = FRotator(0.0f, 500.0f, 0.0f);

	// Note: For faster iteration times these variables, and many more, can be tweaked in the Character Blueprint
	// instead of recompiling to adjust them
	GetCharacterMovement()->JumpZVelocity = 500.f;
	GetCharacterMovement()->AirControl = 0.35f;
	GetCharacterMovement()->MaxWalkSpeed = 500.f;
	GetCharacterMovement()->MinAnalogWalkSpeed = 20.f;
	GetCharacterMovement()->BrakingDecelerationWalking = 2000.f;
	GetCharacterMovement()->BrakingDecelerationFalling = 1500.0f;

	// Create a camera boom (pulls in towards the player if there is a collision)
	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(RootComponent);
	CameraBoom->TargetArmLength = 400.0f;
	CameraBoom->bUsePawnControlRotation = true;

	// Create a follow camera
	FollowCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FollowCamera"));
	FollowCamera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName);
	FollowCamera->bUsePawnControlRotation = false;

	// 攻击组件：rewind 延迟补偿的唯一入口。组件在自身构造函数里 SetIsReplicated(true)，
	// 所以只要挂上，Server RPC 通路就成立（Actor 复制不够）。
	AttackComponent = CreateDefaultSubobject<UAttackComponent>(TEXT("AttackComponent"));

	// Note: The skeletal mesh and anim blueprint references on the Mesh component (inherited from Character) 
	// are set in the derived blueprint asset named ThirdPersonCharacter (to avoid direct content references in C++)
}

void ANetSyncLabCharacter::BeginPlay()
{
	Super::BeginPlay();

	// 把自己登记为 rewind 快照目标 —— 这是 URewindSubsystem::RegisterTarget() 的正式调用者。
	//
	// 为什么必须在这里登记，而不是指望 demo 装置的 DemoDiscoverAndRegister()：
	// 那个每秒扫描被放在 `if (rewind.DemoDrive == 0) return;` 之后，等于把「目标登记」
	// 这个快照系统的必要环节挂在了 demo 的开关上。一旦关掉 DemoDrive（比如想让 P0 自己走、
	// 不要被自动驱动拖走），SnapshotBuffers 就是空的，真人攻击的判定体会打出「目标数=0」，
	// 看起来像「延迟补偿没生效」——又是 §9 那种同症状故障。
	//
	// 客户端不登记：URewindSubsystem 的 ShouldCreateSubsystem 限定 NetMode != NM_Client，
	// 客户端上 GetSubsystem 返回 nullptr，所以判空不是防御性代码，是必需的。
	// 服务器上 P0 与 P1 的 Pawn 都会走到这里，两个目标都登记——判定时由 AttackComponent
	// 自己跳过攻击方（CollectAffectedTargets 的返回值同时含攻击方与靶子）。
	if (UWorld* World = GetWorld())
	{
		if (URewindSubsystem* Rewind = World->GetSubsystem<URewindSubsystem>())
		{
			Rewind->RegisterTarget(this);
			UE_LOG(LogNetSyncLab, Log, TEXT("[REWIND] %s 已登记为快照目标（服务器侧）"), *GetNameSafe(this));
		}
	}
}

void ANetSyncLabCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	// Set up action bindings
	if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerInputComponent)) {
		
		// Jumping
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Started, this, &ACharacter::Jump);
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Completed, this, &ACharacter::StopJumping);

		// Moving
		EnhancedInputComponent->BindAction(MoveAction, ETriggerEvent::Triggered, this, &ANetSyncLabCharacter::Move);
		EnhancedInputComponent->BindAction(MouseLookAction, ETriggerEvent::Triggered, this, &ANetSyncLabCharacter::Look);

		// Looking
		EnhancedInputComponent->BindAction(LookAction, ETriggerEvent::Triggered, this, &ANetSyncLabCharacter::Look);

		// Attacking（IA_Attack，默认鼠标左键）。Started 而不是 Triggered：
		// 攻击是离散事件，按住不放不该每帧发一条 Server RPC。
		// 加空判断：AttackAction 在 BP 里没配时只少一条绑定，不要因此断言崩掉整个输入系统。
		if (AttackAction)
		{
			EnhancedInputComponent->BindAction(AttackAction, ETriggerEvent::Started, this, &ANetSyncLabCharacter::Attack);
		}
		else
		{
			UE_LOG(LogNetSyncLab, Error,
				TEXT("'%s' 的 AttackAction 未配置：请到 BP_ThirdPersonCharacter 的类默认值 Input 分类里指向 IA_Attack"),
				*GetNameSafe(this));
		}
	}
	else
	{
		UE_LOG(LogNetSyncLab, Error, TEXT("'%s' Failed to find an Enhanced Input component! This template is built to use the Enhanced Input system. If you intend to use the legacy system, then you will need to update this C++ file."), *GetNameSafe(this));
	}
}

void ANetSyncLabCharacter::Move(const FInputActionValue& Value)
{
	// input is a Vector2D
	FVector2D MovementVector = Value.Get<FVector2D>();

	// route the input
	DoMove(MovementVector.X, MovementVector.Y);
}

void ANetSyncLabCharacter::Look(const FInputActionValue& Value)
{
	// input is a Vector2D
	FVector2D LookAxisVector = Value.Get<FVector2D>();

	// route the input
	DoLook(LookAxisVector.X, LookAxisVector.Y);
}

void ANetSyncLabCharacter::Attack()
{
	if (!AttackComponent)
	{
		UE_LOG(LogNetSyncLab, Error, TEXT("'%s' 发起攻击时 AttackComponent 为空"), *GetNameSafe(this));
		return;
	}

	// 客户端只报「瞄准方向」，不报时间戳、不报命中结果 —— 客户端不可信（PLAN §3.8）。
	//
	// 方向取 GetActorEyesViewPoint() 而不是相机前向：服务器构造 origin 用的就是它，
	// 两端必须同源，否则会出现视差——玩家照着瞄准线打，服务器从别处起手判不中。
	//
	// 本函数在 P0（Listen Server 主机本地玩家）也会走到：HasAuthority() 为真时
	// StartAttack 内部直接走权威判定、LerpMilliseconds 传 0，正是判据 V3 要验的路径。
	FVector EyeLocation = FVector::ZeroVector;
	FRotator EyeRotation = FRotator::ZeroRotator;
	GetActorEyesViewPoint(EyeLocation, EyeRotation);

	const FVector Aim = EyeRotation.Vector();

	UE_LOG(LogNetSyncLab, Log, TEXT("[ATTACK] %s locallyControlled=%d authority=%d aim=%s"),
		*GetNameSafe(this), IsLocallyControlled() ? 1 : 0, HasAuthority() ? 1 : 0, *Aim.ToString());

	AttackComponent->StartAttack(Aim);
}

void ANetSyncLabCharacter::DoMove(float Right, float Forward)
{
	if (GetController() != nullptr)
	{
		// find out which way is forward
		const FRotator Rotation = GetController()->GetControlRotation();
		const FRotator YawRotation(0, Rotation.Yaw, 0);

		// get forward vector
		const FVector ForwardDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::X);

		// get right vector 
		const FVector RightDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::Y);

		// add movement 
		AddMovementInput(ForwardDirection, Forward);
		AddMovementInput(RightDirection, Right);
	}
}

void ANetSyncLabCharacter::DoLook(float Yaw, float Pitch)
{
	if (GetController() != nullptr)
	{
		// add yaw and pitch input to controller
		AddControllerYawInput(Yaw);
		AddControllerPitchInput(Pitch);
	}
}

void ANetSyncLabCharacter::DoJumpStart()
{
	// signal the character to jump
	Jump();
}

void ANetSyncLabCharacter::DoJumpEnd()
{
	// signal the character to stop jumping
	StopJumping();
}
