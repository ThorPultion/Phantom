// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "OnlineSessionSettings.h"
#include "SessionSubsystem.generated.h"

// Session event delegates for UI widgets to bind and respond to
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnSessionCreateComplete, bool, bWasSuccessful);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnSessionDestroyComplete, bool, bWasSuccessful);

/**
 * 
 */
UCLASS(BlueprintType)
class NETWORKCORE_API USessionSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()
	
public:
	USessionSubsystem();

	// UGameInstanceSubsystem interface overrides
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** 
	 * Starts creating a lobby and listen server.
	 * @param MaxPublicConnections Maximum number of players allowed in the session.
	 * @param CustomSessionName The display name for the session.
	 * @param LevelPath The target maps path ("/Game/Maps/L_LobbyLevel" for example)
	 */
	UFUNCTION(BlueprintCallable, Category = "Networking|Sessions")
	void HostSession(const int32 MaxPublicConnections, const FString& CustomSessionName, const FString& LevelPath);

	/** Destroys the current active session */
	UFUNCTION(BlueprintCallable, Category = "Networking|Sessions")
	void DestroyCurrentSession();

	/** Blueprint assignable event for UI components */
	UPROPERTY(BlueprintAssignable, Category = "Networking|Sessions")
	FOnSessionCreateComplete OnSessionCreateComplete;
	
	UPROPERTY(BlueprintAssignable, Category = "Networking|Sessions")
	FOnSessionDestroyComplete OnSessionDestroyComplete;

protected:
	// Internal delegates for OnlineSubsystem
	void OnCreateSessionComplete(const FName SessionName, const bool bWasSuccessful);
	void OnDestroySessionComplete(const FName SessionName, const bool bWasSuccessful);
	void OnSessionUserInviteAccepted(const bool bWasSuccessful, const int32 ControllerId, FUniqueNetIdPtr UserId, const FOnlineSessionSearchResult& InviteResult);
	void OnJoinSessionComplete(FName SessionName, EOnJoinSessionCompleteResult::Type Result);

private:
	TSharedPtr<FOnlineSessionSettings> LastSessionSettings;
	
	// Tracking if we are waiting to create a session due to async destruction
	bool bIsSessionCreationQueued = false;
	
	// Stored level path for use inside asynchronous callbacks after session creation succeeds
	FString CachedTargetLevelPath;
	
	// Stores an accepted invite/presence session result until an existing session finishes destruction
	TOptional<FOnlineSessionSearchResult> PendingInviteResult;
	
	// Tracking whether a session join is queued due to async destruction
	bool bIsJoinQueued = false;
	
	// Internal join helper
	void JoinSession(const FOnlineSessionSearchResult& SessionResult);

	// Internal delegates and handles for tracking cleanup
	FOnCreateSessionCompleteDelegate CreateSessionCompleteDelegate;
	FDelegateHandle CreateSessionCompleteDelegateHandle;

	FOnDestroySessionCompleteDelegate DestroySessionCompleteDelegate;
	FDelegateHandle DestroySessionCompleteDelegateHandle;
	
	FOnSessionUserInviteAcceptedDelegate SessionUserInviteAcceptedDelegate;
	FDelegateHandle SessionUserInviteAcceptedDelegateHandle;

	FOnJoinSessionCompleteDelegate JoinSessionCompleteDelegate;
	FDelegateHandle JoinSessionCompleteDelegateHandle;
};