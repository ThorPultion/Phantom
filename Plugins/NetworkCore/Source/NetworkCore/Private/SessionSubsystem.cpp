// Fill out your copyright notice in the Description page of Project Settings.


#include "SessionSubsystem.h"
#include "OnlineSubsystemUtils.h"
#include "OnlineSessionSettings.h"
#include "Online/OnlineSessionNames.h"

// We only want the delegate setup and level path reset to happen once at the very beginning of running the game, so
// we use the initializer list.
USessionSubsystem::USessionSubsystem()
	: CachedTargetLevelPath(TEXT(""))
	, CreateSessionCompleteDelegate(FOnCreateSessionCompleteDelegate::CreateUObject(this, &ThisClass::OnCreateSessionComplete))
	, DestroySessionCompleteDelegate(FOnDestroySessionCompleteDelegate::CreateUObject(this, &ThisClass::OnDestroySessionComplete))
	, SessionUserInviteAcceptedDelegate(FOnSessionUserInviteAcceptedDelegate::CreateUObject(this, &ThisClass::OnSessionUserInviteAccepted))
	, JoinSessionCompleteDelegate(FOnJoinSessionCompleteDelegate::CreateUObject(this, &ThisClass::OnJoinSessionComplete))
{
}

void USessionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	
	if (const IOnlineSessionPtr SessionInterface = Online::GetSessionInterface(GetWorld()))
	{
		// This is called when a user accepts a steam game invite
		SessionUserInviteAcceptedDelegateHandle =
			SessionInterface->AddOnSessionUserInviteAcceptedDelegate_Handle(SessionUserInviteAcceptedDelegate);
	}
}

void USessionSubsystem::Deinitialize()
{
	if (const IOnlineSessionPtr SessionInterface = Online::GetSessionInterface(GetWorld()))
	{
		SessionInterface->ClearOnSessionUserInviteAcceptedDelegate_Handle(SessionUserInviteAcceptedDelegateHandle);
		SessionInterface->ClearOnJoinSessionCompleteDelegate_Handle(JoinSessionCompleteDelegateHandle);
	}
	
	Super::Deinitialize();
}

void USessionSubsystem::HostSession(const int32 MaxPublicConnections, const FString& CustomSessionName, const FString& LevelPath)
{
	// Fetching session interface dynamically to avoid holding stale persistent shared pointer
	// references which could persist through PIE when testing.
	const IOnlineSessionPtr SessionInterface = Online::GetSessionInterface(GetWorld());
	if (!SessionInterface.IsValid())
	{
		// Telling listeners that session creation was unsuccessful
		OnSessionCreateComplete.Broadcast(false);
		return;
	}
	
	// Caching the level path so that we know where to travel when the session is created
	CachedTargetLevelPath = LevelPath;
	
	// Configuring Session / Lobby parameters
	LastSessionSettings = MakeShareable(new FOnlineSessionSettings());
	LastSessionSettings->bIsLANMatch = false;
	LastSessionSettings->NumPublicConnections = MaxPublicConnections;
	LastSessionSettings->bAllowJoinInProgress = true;
	LastSessionSettings->bAllowJoinViaPresence = true;
	LastSessionSettings->bUsesPresence = true;
	LastSessionSettings->bUseLobbiesIfAvailable = true;
	LastSessionSettings->bShouldAdvertise = true;
	LastSessionSettings->bAllowInvites = true;
	LastSessionSettings->bIsDedicated = false;	// We are using the listen server architecture
	LastSessionSettings->bUsesStats = true;
	LastSessionSettings->bUseLobbiesVoiceChatIfAvailable = true;

	// Setting the level according to the input level path
	LastSessionSettings->Set(
		SETTING_MAPNAME, CachedTargetLevelPath, EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	
	// Setting the session name according to input
	LastSessionSettings->Set(
		FName(TEXT("SERVER_NAME")), CustomSessionName, EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	
	// Intercepting if an active session exists so we can destroy it first
	FNamedOnlineSession* ExistingSession = SessionInterface->GetNamedSession(NAME_GameSession);
	if (ExistingSession != nullptr && ExistingSession->SessionState != EOnlineSessionState::NoSession)
	{
		// The session creation is now queued. The session will be created when the previous is destroyed
		bIsSessionCreationQueued = true; 
		
		DestroyCurrentSession();
		return;
	}
	
	// We are now creating the session
	bIsSessionCreationQueued = false;

	// Clearing out any existing session delegate bindings
	SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteDelegateHandle);

	// Binding to internal session delegate
	CreateSessionCompleteDelegateHandle = 
		SessionInterface->AddOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteDelegate);
	
	const UGameInstance* GameInstance = GetGameInstance();
	const ULocalPlayer* LocalPlayer = IsValid(GameInstance) ? GameInstance->GetFirstGamePlayer() : nullptr;
	FUniqueNetIdRepl PlayerId = IsValid(LocalPlayer) ? LocalPlayer->GetCachedUniqueNetId() : FUniqueNetIdRepl();
	
	// Try cached UniqueNetId first. If invalid, fall back to PreferredUniqueNetId.
	// This is often the case when testing through editor
	if (!PlayerId.IsValid() && IsValid(LocalPlayer))
	{
		PlayerId = LocalPlayer->GetPreferredUniqueNetId();
	}
	
	if (!IsValid(GameInstance) || !IsValid(LocalPlayer) || !PlayerId.IsValid())
	{
		// Clearing out the session delegate binding we just made since we have insufficient data to create the session
		SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteDelegateHandle);
		
		// Telling listeners session creation failed
		OnSessionCreateComplete.Broadcast(false);
		return;
	}

	// Creating the session based on the settings and the local players net id.
	// Cleaning up if session creation fails
	if (!SessionInterface->CreateSession(*PlayerId.GetUniqueNetId(), NAME_GameSession, *LastSessionSettings))
	{
		SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteDelegateHandle);
		OnSessionCreateComplete.Broadcast(false);
	}
}

void USessionSubsystem::OnCreateSessionComplete(const FName SessionName, const bool bWasSuccessful)
{
	const IOnlineSessionPtr SessionInterface = Online::GetSessionInterface(GetWorld());
	if (SessionInterface.IsValid())
	{
		SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteDelegateHandle);
	}

	if (!bWasSuccessful)
	{
		// Telling listeners the session creation failed
		OnSessionCreateComplete.Broadcast(false);
		return;
	}

	// Telling listeners the session has been successfully created
	OnSessionCreateComplete.Broadcast(true);

	// Traveling host into level with ?listen parameter appended to the level path due to
	// using the listen server architecture.
	UWorld* World = GetWorld();
	if (IsValid(World) && !CachedTargetLevelPath.IsEmpty())
	{
		// ?listen opens the level as a listen server
		const FString TravelURL = CachedTargetLevelPath + TEXT("?listen");
		World->ServerTravel(TravelURL, true, false);
	}
}

void USessionSubsystem::DestroyCurrentSession()
{
	const IOnlineSessionPtr SessionInterface = Online::GetSessionInterface(GetWorld());
	if (!SessionInterface.IsValid()) return;

	// Clearing previous destruction delegate handle before setting a new one
	SessionInterface->ClearOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteDelegateHandle);
	DestroySessionCompleteDelegateHandle =
		SessionInterface->AddOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteDelegate);

	// Destroying the current session
	if (!SessionInterface->DestroySession(NAME_GameSession))
	{
		// If destruction fails, clearing the delegate we just set
		SessionInterface->ClearOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteDelegateHandle);
	}
}

void USessionSubsystem::OnDestroySessionComplete(const FName SessionName, const bool bWasSuccessful)
{
	const IOnlineSessionPtr SessionInterface = Online::GetSessionInterface(GetWorld());
	if (SessionInterface.IsValid())
	{
		// Clearing delegate when the session destruction is successful
		SessionInterface->ClearOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteDelegateHandle);
	}
	
	// Telling listeners the session has been successfully destroyed
	OnSessionDestroyComplete.Broadcast(bWasSuccessful);

	if (!bWasSuccessful)
	{
		// Clearing the queued host flag so a failed session destruction does not leave a
		// pending host session creation behind.
		bIsSessionCreationQueued = false;
		return;
	}
	
	// Prioritizing a queued invite join once the previous session is destroyed
	if (bIsJoinQueued && PendingInviteResult.IsSet())
	{
		const FOnlineSessionSearchResult ResultToJoin = PendingInviteResult.GetValue();
		PendingInviteResult.Reset();
		bIsJoinQueued = false;
		
		JoinSession(ResultToJoin);
		return;
	}
		
	// Resuming queued session hosting now that the old session is gone
	if (bIsSessionCreationQueued && LastSessionSettings.IsValid())
	{
		bIsSessionCreationQueued = false;

		// Extracting parameters back from LastSessionSettings to pass them along
		const int32 MaxConnections = LastSessionSettings->NumPublicConnections;
		
		FString ServerName;
		LastSessionSettings->Get(FName(TEXT("SERVER_NAME")), ServerName);

		HostSession(MaxConnections, ServerName, CachedTargetLevelPath);
	}
}

void USessionSubsystem::OnSessionUserInviteAccepted(
	const bool bWasSuccessful,
	const int32 ControllerId,
	FUniqueNetIdPtr UserId,
	const FOnlineSessionSearchResult& InviteResult)
{
	// Ignoring unsuccessful attempts and invalid InviteResults
	if (!bWasSuccessful || !InviteResult.IsValid())
	{
		return;
	}

	const IOnlineSessionPtr SessionInterface = Online::GetSessionInterface(GetWorld());
	if (!SessionInterface.IsValid())
	{
		return;
	}

	// If already in a session, destroy it first and queue the join (mirroring HostSession's pattern)
	if (const FNamedOnlineSession* ExistingSession = SessionInterface->GetNamedSession(NAME_GameSession))
	{
		if (ExistingSession->SessionState != EOnlineSessionState::NoSession)
		{
			PendingInviteResult = InviteResult;
			bIsJoinQueued = true;
			DestroyCurrentSession();
			return;
		}
	}

	// No active session to destroy, so join the invited session immediately
	JoinSession(InviteResult);
}

void USessionSubsystem::JoinSession(const FOnlineSessionSearchResult& SessionResult)
{
	const IOnlineSessionPtr SessionInterface = Online::GetSessionInterface(GetWorld());
	const UGameInstance* GameInstance = GetGameInstance();
	const ULocalPlayer* LocalPlayer = IsValid(GameInstance) ? GameInstance->GetFirstGamePlayer() : nullptr;

	// Matching HostSessions fallback so editor/PIE testing works when cached net ID is unset
	FUniqueNetIdRepl PlayerId = IsValid(LocalPlayer) ? LocalPlayer->GetCachedUniqueNetId() : FUniqueNetIdRepl();
	if (!PlayerId.IsValid() && IsValid(LocalPlayer))
	{
		PlayerId = LocalPlayer->GetPreferredUniqueNetId();
	}

	// Avoiding joining a session if any data is invalid
	if (!SessionInterface.IsValid() || !PlayerId.IsValid() || !SessionResult.IsValid())
	{
		return;
	}

	// This delegate is called when JoinSession has succeeded
	SessionInterface->ClearOnJoinSessionCompleteDelegate_Handle(JoinSessionCompleteDelegateHandle);
	JoinSessionCompleteDelegateHandle =
		SessionInterface->AddOnJoinSessionCompleteDelegate_Handle(JoinSessionCompleteDelegate);

	// If our session joining fails, we want to clear the delegate since we will not be hearing back from it
	if (!SessionInterface->JoinSession(*PlayerId.GetUniqueNetId(), NAME_GameSession, SessionResult))
	{
		SessionInterface->ClearOnJoinSessionCompleteDelegate_Handle(JoinSessionCompleteDelegateHandle);
	}
}

void USessionSubsystem::OnJoinSessionComplete(FName SessionName, EOnJoinSessionCompleteResult::Type Result)
{
	const IOnlineSessionPtr SessionInterface = Online::GetSessionInterface(GetWorld());
	if (SessionInterface.IsValid())
	{
		SessionInterface->ClearOnJoinSessionCompleteDelegate_Handle(JoinSessionCompleteDelegateHandle);
	}

	if (Result != EOnJoinSessionCompleteResult::Success)
	{
		return;
	}

	// Resolving the platform specific connection string (IP/port or lobby travel URL) for the joined session
	FString ConnectInfo;
	if (!SessionInterface.IsValid() || !SessionInterface->GetResolvedConnectString(SessionName, ConnectInfo))
	{
		return;
	}

	// Grabbing the local player controller so we can travel the client into the hosts map
	APlayerController* PlayerController = nullptr;
	if (const UGameInstance* GameInstance = GetGameInstance())
	{
		PlayerController = GameInstance->GetFirstLocalPlayerController(GetWorld());
	}

	if (!IsValid(PlayerController))
	{
		return;
	}
	
	// TRAVEL_Absolute replaces the current client URL with the resolved host address
	PlayerController->ClientTravel(ConnectInfo, ETravelType::TRAVEL_Absolute);
}