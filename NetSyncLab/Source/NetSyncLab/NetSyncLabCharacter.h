// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "Logging/LogMacros.h"
#include "NetSyncLabCharacter.generated.h"

class USpringArmComponent;
class UCameraComponent;
class UInputAction;
class UAttackComponent;
struct FInputActionValue;

DECLARE_LOG_CATEGORY_EXTERN(LogTemplateCharacter, Log, All);

/**
 *  A simple player-controllable third person character
 *  Implements a controllable orbiting camera
 */
UCLASS(abstract)
class ANetSyncLabCharacter : public ACharacter
{
	GENERATED_BODY()

	/** Camera boom positioning the camera behind the character */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	USpringArmComponent* CameraBoom;

	/** Follow camera */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	UCameraComponent* FollowCamera;

	/**
	 * 攻击组件：Phase 3 延迟补偿（rewind）的唯一入口。
	 *
	 * 必须在 C++ 构造函数里 CreateDefaultSubobject 挂上，不要在蓝图里手工加：
	 *  - 组件自身 SetIsReplicated(true)（见 UAttackComponent 构造函数），
	 *    靠 Actor 复制不够，否则 Server RPC 会被静默丢弃；
	 *  - 之前全工程没有任何挂载点，导致 StartAttack 零调用者、rewind 整条链路不可观测。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	UAttackComponent* AttackComponent;
	
protected:

	/** Jump Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* JumpAction;

	/** Move Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* MoveAction;

	/** Look Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* LookAction;

	/** Mouse Look Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* MouseLookAction;

	/**
	 * Attack Input Action（IA_Attack，默认绑鼠标左键，映射加在 IMC_Default 里）。
	 *
	 * 这是 StartAttack 的第一个真实调用者——在此之前整条 rewind 链路没有触发入口，
	 * 只能靠 URewindSubsystem 的 demo 假攻击看 ComputeRewindTime 的中间值，
	 * 无法验「P1 攻击 / P0 攻击」这两条判据（方案 §3.7 的 V1~V3）。
	 *
	 * 必须在 BP_ThirdPersonCharacter 的类默认值里指到 /Game/Input/Actions/IA_Attack，
	 * 留空只会打一条 Error，不会崩。
	 */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* AttackAction;

public:

	/** Constructor */
	ANetSyncLabCharacter();	

protected:

	/** Initialize input action bindings */
	virtual void SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent) override;

	/** 服务器侧把自己登记为 rewind 快照目标（RegisterTarget 的正式调用者） */
	virtual void BeginPlay() override;

protected:

	/** Called for movement input */
	void Move(const FInputActionValue& Value);

	/** Called for looking input */
	void Look(const FInputActionValue& Value);

	/** Called for attack input：采客户端瞄准方向，交给 AttackComponent 发起权威判定 */
	void Attack();

public:

	/** Handles move inputs from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoMove(float Right, float Forward);

	/** Handles look inputs from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoLook(float Yaw, float Pitch);

	/** Handles jump pressed inputs from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoJumpStart();

	/** Handles jump pressed inputs from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoJumpEnd();

public:

	/** Returns CameraBoom subobject **/
	FORCEINLINE class USpringArmComponent* GetCameraBoom() const { return CameraBoom; }

	/** Returns FollowCamera subobject **/
	FORCEINLINE class UCameraComponent* GetFollowCamera() const { return FollowCamera; }

	/** Returns AttackComponent subobject **/
	FORCEINLINE class UAttackComponent* GetAttackComponent() const { return AttackComponent; }
};

