/**
 *  @file PandoraSDK/src/Managers/ClusterManager.cc
 * 
 *  @brief Implementation of the cluster manager class.
 * 
 *  $Log: $
 */

#include "Managers/ClusterManager.h"

#include "Objects/Cluster.h"

#include "Pandora/ObjectFactory.h"

#include <algorithm>
#include <iterator>

namespace pandora
{

ClusterManager::ClusterManager(const Pandora *const pPandora) :
    AlgorithmObjectManager<Cluster>(pPandora)
{
    PANDORA_THROW_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->CreateInitialLists());
}

//------------------------------------------------------------------------------------------------------------------------------------------

ClusterManager::~ClusterManager()
{
    (void) this->EraseAllContent();
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterManager::Create(const object_creation::Cluster::Parameters &parameters, const Cluster *&pCluster,
    const ObjectFactory<object_creation::Cluster::Parameters, object_creation::Cluster::Object> &factory)
{
    pCluster = nullptr;

    try
    {
        if (!m_canMakeNewObjects)
            throw StatusCodeException(STATUS_CODE_NOT_ALLOWED);

        NameToListMap::iterator iter = m_nameToListMap.find(m_currentListName);

        if (m_nameToListMap.end() == iter)
             throw StatusCodeException(STATUS_CODE_NOT_INITIALIZED);

        PANDORA_THROW_RESULT_IF(STATUS_CODE_SUCCESS, !=, factory.Create(parameters, pCluster));

        if (!pCluster)
             throw StatusCodeException(STATUS_CODE_FAILURE);

        iter->second->push_back(pCluster);
        pCluster->m_pOwnerClusterList = iter->second;
        pCluster->m_ownerListIter = std::prev(iter->second->end());
        this->BumpStateEpoch();
        return STATUS_CODE_SUCCESS;
    }
    catch (StatusCodeException &statusCodeException)
    {
        std::cout << "Failed to create cluster: " << statusCodeException.ToString() << std::endl;
        delete pCluster;
        pCluster = nullptr;
        return statusCodeException.GetStatusCode();
    }
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterManager::AlterMetadata(const Cluster *const pCluster, const object_creation::Cluster::Metadata &metadata) const
{
    return this->Modifiable(pCluster)->AlterMetadata(metadata);
}

//------------------------------------------------------------------------------------------------------------------------------------------

template <>
bool ClusterManager::IsAvailable(const Cluster *const pCluster) const
{
    return pCluster->IsAvailable();
}

template <>
bool ClusterManager::IsAvailable(const ClusterList *const pClusterList) const
{
    bool isAvailable(true);

    for (const Cluster *const pCluster : *pClusterList)
        isAvailable &= this->IsAvailable(pCluster);

    return isAvailable;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template <>
void ClusterManager::SetAvailability(const Cluster *const pCluster, bool isAvailable) const
{
    this->Modifiable(pCluster)->SetAvailability(isAvailable);
}

template <>
void ClusterManager::SetAvailability(const ClusterList *const pClusterList, bool isAvailable) const
{
    for (const Cluster *const pCluster : *pClusterList)
        this->SetAvailability(pCluster, isAvailable);
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterManager::AddToCluster(const Cluster *const pCluster, const CaloHit *const pCaloHit)
{
    const StatusCode sc(this->Modifiable(pCluster)->AddCaloHit(pCaloHit));
    if (STATUS_CODE_SUCCESS == sc)
        this->BumpStateEpoch();
    return sc;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterManager::RemoveFromCluster(const Cluster *const pCluster, const CaloHit *const pCaloHit)
{
    const StatusCode sc(this->Modifiable(pCluster)->RemoveCaloHit(pCaloHit));
    if (STATUS_CODE_SUCCESS == sc)
        this->BumpStateEpoch();
    return sc;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterManager::AddIsolatedToCluster(const Cluster *const pCluster, const CaloHit *const pCaloHit)
{
    const StatusCode sc(this->Modifiable(pCluster)->AddIsolatedCaloHit(pCaloHit));
    if (STATUS_CODE_SUCCESS == sc)
        this->BumpStateEpoch();
    return sc;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterManager::RemoveIsolatedFromCluster(const Cluster *const pCluster, const CaloHit *const pCaloHit)
{
    const StatusCode sc(this->Modifiable(pCluster)->RemoveIsolatedCaloHit(pCaloHit));
    if (STATUS_CODE_SUCCESS == sc)
        this->BumpStateEpoch();
    return sc;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterManager::MergeAndDeleteClusters(const Cluster *const pClusterToEnlarge, const Cluster *const pClusterToDelete)
{
    if (pClusterToEnlarge == pClusterToDelete)
        return STATUS_CODE_INVALID_PARAMETER;

    if (m_currentListName.empty())
        return STATUS_CODE_NOT_INITIALIZED;

    NameToListMap::iterator listIter = m_nameToListMap.find(m_currentListName);
    if (m_nameToListMap.end() == listIter)
        return STATUS_CODE_NOT_INITIALIZED;

    ClusterList *const pList(listIter->second);
    ClusterList::iterator clusterToEnlargeIter = this->FindObjectInList(pList, pClusterToEnlarge);
    ClusterList::iterator clusterToDeleteIter = this->FindObjectInList(pList, pClusterToDelete);

    if ((pList->end() == clusterToEnlargeIter) || (pList->end() == clusterToDeleteIter))
        return STATUS_CODE_NOT_FOUND;

    PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->Modifiable(pClusterToEnlarge)->AddHitsFromSecondCluster(pClusterToDelete));

    clusterToDeleteIter = pList->erase(clusterToDeleteIter);
    delete pClusterToDelete;
    this->BumpStateEpoch();

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterManager::MergeAndDeleteClusters(const Cluster *const pClusterToEnlarge, const Cluster *const pClusterToDelete, const std::string &enlargeListName,
    const std::string &deleteListName)
{
    if (pClusterToEnlarge == pClusterToDelete)
        return STATUS_CODE_INVALID_PARAMETER;

    if (enlargeListName == deleteListName)
    {
        NameToListMap::iterator listIter = m_nameToListMap.find(enlargeListName);
        if (m_nameToListMap.end() == listIter)
            return STATUS_CODE_NOT_INITIALIZED;

        ClusterList *const pList(listIter->second);
        ClusterList::iterator clusterToEnlargeIter = this->FindObjectInList(pList, pClusterToEnlarge);
        ClusterList::iterator clusterToDeleteIter = this->FindObjectInList(pList, pClusterToDelete);

        if ((pList->end() == clusterToEnlargeIter) || (pList->end() == clusterToDeleteIter))
            return STATUS_CODE_NOT_FOUND;

        PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->Modifiable(pClusterToEnlarge)->AddHitsFromSecondCluster(pClusterToDelete));

        clusterToDeleteIter = pList->erase(clusterToDeleteIter);
        delete pClusterToDelete;
        this->BumpStateEpoch();

        return STATUS_CODE_SUCCESS;
    }

    NameToListMap::iterator enlargeListIter = m_nameToListMap.find(enlargeListName);
    NameToListMap::iterator deleteListIter = m_nameToListMap.find(deleteListName);

    if ((m_nameToListMap.end() == enlargeListIter) || (m_nameToListMap.end() == deleteListIter))
        return STATUS_CODE_NOT_INITIALIZED;

    ClusterList::iterator clusterToEnlargeIter = this->FindObjectInList(enlargeListIter->second, pClusterToEnlarge);
    ClusterList::iterator clusterToDeleteIter = this->FindObjectInList(deleteListIter->second, pClusterToDelete);

    if ((enlargeListIter->second->end() == clusterToEnlargeIter) || (deleteListIter->second->end() == clusterToDeleteIter))
        return STATUS_CODE_NOT_FOUND;

    PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->Modifiable(pClusterToEnlarge)->AddHitsFromSecondCluster(pClusterToDelete));

    clusterToDeleteIter = deleteListIter->second->erase(clusterToDeleteIter);
    delete pClusterToDelete;
    this->BumpStateEpoch();

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterManager::AddTrackAssociation(const Cluster *const pCluster, const Track *const pTrack) const
{
    const StatusCode sc(this->Modifiable(pCluster)->AddTrackAssociation(pTrack));
    if (STATUS_CODE_SUCCESS == sc)
        this->BumpStateEpoch();
    return sc;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterManager::RemoveTrackAssociation(const Cluster *const pCluster, const Track *const pTrack) const
{
    const StatusCode sc(this->Modifiable(pCluster)->RemoveTrackAssociation(pTrack));
    if (STATUS_CODE_SUCCESS == sc)
        this->BumpStateEpoch();
    return sc;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterManager::RemoveAllTrackAssociations() const
{
    for (const NameToListMap::value_type &mapEntry : m_nameToListMap)
    {
        for (const Cluster *const pCluster : *mapEntry.second)
        {
            if (pCluster->GetAssociatedTrackList().empty())
                continue;

            const TrackList trackList(pCluster->GetAssociatedTrackList());

            for (const Track *const pTrack : trackList)
                PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->RemoveTrackAssociation(pCluster, pTrack));
        }
    }

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterManager::RemoveCurrentTrackAssociations(TrackList &danglingTracks) const
{
    NameToListMap::const_iterator iter = m_nameToListMap.find(m_currentListName);

    if (m_nameToListMap.end() == iter)
        return STATUS_CODE_NOT_INITIALIZED;

    for (const Cluster *const pCluster : *iter->second)
    {
        if (pCluster->GetAssociatedTrackList().empty())
            continue;

        const TrackList trackList(pCluster->GetAssociatedTrackList());

        danglingTracks.insert(danglingTracks.end(), trackList.begin(), trackList.end());

        for (const Track *const pTrack : trackList)
            PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->RemoveTrackAssociation(pCluster, pTrack));
    }

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

StatusCode ClusterManager::RemoveTrackAssociations(const TrackToClusterMap &trackToClusterList) const
{
    for (TrackToClusterMap::const_iterator iter = trackToClusterList.begin(), iterEnd = trackToClusterList.end(); iter != iterEnd; ++iter)
        PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->RemoveTrackAssociation(iter->second, iter->first));

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

bool ClusterManager::IsTcaCacheValid(const uint64_t trackEpoch, const uint64_t caloHitEpoch, const float lowEnergyCut,
    const float maxTrackClusterDistance, const unsigned int maxSearchLayer, const float parallelDistanceCut,
    const float minTrackClusterCosAngle) const
{
    return (m_tcaCache.m_valid &&
            (m_tcaCache.m_clusterEpoch == this->GetStateEpoch()) &&
            (m_tcaCache.m_trackEpoch == trackEpoch) &&
            (m_tcaCache.m_caloHitEpoch == caloHitEpoch) &&
            (m_tcaCache.m_maxSearchLayer == maxSearchLayer) &&
            (m_tcaCache.m_lowEnergyCut == lowEnergyCut) &&
            (m_tcaCache.m_maxTrackClusterDistance == maxTrackClusterDistance) &&
            (m_tcaCache.m_parallelDistanceCut == parallelDistanceCut) &&
            (m_tcaCache.m_minTrackClusterCosAngle == minTrackClusterCosAngle));
}

//------------------------------------------------------------------------------------------------------------------------------------------

void ClusterManager::RecordTcaCache(const uint64_t trackEpoch, const uint64_t caloHitEpoch, const float lowEnergyCut,
    const float maxTrackClusterDistance, const unsigned int maxSearchLayer, const float parallelDistanceCut,
    const float minTrackClusterCosAngle) const
{
    m_tcaCache.m_clusterEpoch = this->GetStateEpoch();
    m_tcaCache.m_trackEpoch = trackEpoch;
    m_tcaCache.m_caloHitEpoch = caloHitEpoch;
    m_tcaCache.m_lowEnergyCut = lowEnergyCut;
    m_tcaCache.m_maxTrackClusterDistance = maxTrackClusterDistance;
    m_tcaCache.m_maxSearchLayer = maxSearchLayer;
    m_tcaCache.m_parallelDistanceCut = parallelDistanceCut;
    m_tcaCache.m_minTrackClusterCosAngle = minTrackClusterCosAngle;
    m_tcaCache.m_valid = true;
}

} // namespace pandora
