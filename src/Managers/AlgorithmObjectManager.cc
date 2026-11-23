/**
 *  @file   PandoraSDK/src/Managers/AlgorithmObjectManager.cc
 * 
 *  @brief  Implementation of the algorithm object manager class.
 * 
 *  $Log: $
 */

#include "Managers/AlgorithmObjectManager.h"

#include "Objects/Cluster.h"
#include "Objects/ParticleFlowObject.h"
#include "Objects/Vertex.h"

#include <algorithm>
#include <iterator>

namespace pandora
{

template<typename T>
void AlgorithmObjectManager<T>::OnObjectAddedToList(const T *const, const ObjectList *const, typename ObjectList::iterator) const
{
}

template<>
void AlgorithmObjectManager<Cluster>::OnObjectAddedToList(const Cluster *const pCluster, const ClusterList *const pList,
    ClusterList::iterator iter) const
{
    pCluster->m_pOwnerClusterList = pList;
    pCluster->m_ownerListIter = iter;
}

template<typename T>
typename AlgorithmObjectManager<T>::ObjectList::iterator AlgorithmObjectManager<T>::FindObjectInList(
    ObjectList *const pList, const T *const pT) const
{
    return std::find(pList->begin(), pList->end(), pT);
}

template<>
ClusterList::iterator AlgorithmObjectManager<Cluster>::FindObjectInList(ClusterList *const pList, const Cluster *const pCluster) const
{
    if ((pCluster->m_pOwnerClusterList == pList) && (pCluster->m_ownerListIter != pList->end()) && (*(pCluster->m_ownerListIter) == pCluster))
        return pCluster->m_ownerListIter;
    return std::find(pList->begin(), pList->end(), pCluster);
}

template<typename T>
bool AlgorithmObjectManager<T>::IsObjectInList(const ObjectList *const pList, const T *const pT) const
{
    return (pList->end() != std::find(pList->begin(), pList->end(), pT));
}

template<>
bool AlgorithmObjectManager<Cluster>::IsObjectInList(const ClusterList *const pList, const Cluster *const pCluster) const
{
    if (pList->empty())
        return false;
    if (pCluster->m_pOwnerClusterList == pList)
        return true;
    if (nullptr != pCluster->m_pOwnerClusterList)
        return false;
    return (pList->end() != std::find(pList->begin(), pList->end(), pCluster));
}

template<typename T>
AlgorithmObjectManager<T>::AlgorithmObjectManager(const Pandora *const pPandora) :
    Manager<T>(pPandora),
    m_canMakeNewObjects(false)
{
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
AlgorithmObjectManager<T>::~AlgorithmObjectManager()
{
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::CreateTemporaryListAndSetCurrent(const Algorithm *const pAlgorithm, std::string &temporaryListName)
{
    m_canMakeNewObjects = true;
    return Manager<T>::CreateTemporaryListAndSetCurrent(pAlgorithm, temporaryListName);
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::MoveObjectsToTemporaryListAndSetCurrent(const Algorithm *const pAlgorithm, const std::string &originalListName,
    std::string &temporaryListName, const ObjectList &objectsToMove)
{
    if (objectsToMove.empty())
        return STATUS_CODE_NOT_INITIALIZED;

    PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->CreateTemporaryListAndSetCurrent(pAlgorithm, temporaryListName));
    PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->MoveObjectsBetweenLists(temporaryListName, originalListName, &objectsToMove));

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::SaveObjects(const std::string &targetListName, const std::string &sourceListName)
{
    typename Manager<T>::NameToListMap::iterator targetObjectListIter = Manager<T>::m_nameToListMap.find(targetListName);

    if (Manager<T>::m_nameToListMap.end() == targetObjectListIter)
    {
        Manager<T>::m_nameToListMap[targetListName] = new ObjectList;
        Manager<T>::m_savedLists.insert(targetListName);
    }

    return this->MoveObjectsBetweenLists(targetListName, sourceListName);
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::SaveObjects(const std::string &targetListName, const std::string &sourceListName, const ObjectList &objectsToSave)
{
    if (objectsToSave.empty())
        return STATUS_CODE_NOT_INITIALIZED;

    typename Manager<T>::NameToListMap::iterator targetObjectListIter = Manager<T>::m_nameToListMap.find(targetListName);

    if (Manager<T>::m_nameToListMap.end() == targetObjectListIter)
    {
        Manager<T>::m_nameToListMap[targetListName] = new ObjectList;
        Manager<T>::m_savedLists.insert(targetListName);
    }

    return this->MoveObjectsBetweenLists(targetListName, sourceListName, &objectsToSave);
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::MoveObjectsBetweenLists(const std::string &targetListName, const std::string &sourceListName,
    const ObjectList *const pObjectSubset)
{
    if (Manager<T>::m_nullListName == targetListName)
        return STATUS_CODE_NOT_ALLOWED;

    typename Manager<T>::NameToListMap::iterator sourceListIter = Manager<T>::m_nameToListMap.find(sourceListName);

    if (Manager<T>::m_nameToListMap.end() == sourceListIter)
        return STATUS_CODE_NOT_FOUND;

    if (sourceListIter->second->empty())
        return STATUS_CODE_NOT_INITIALIZED;

    typename Manager<T>::NameToListMap::iterator targetListIter = Manager<T>::m_nameToListMap.find(targetListName);

    if (Manager<T>::m_nameToListMap.end() == targetListIter)
        return STATUS_CODE_FAILURE;

    if (!pObjectSubset)
    {
        const bool targetWasEmpty(targetListIter->second->empty());
        for (const T *const pT : *sourceListIter->second)
        {
            if (!targetWasEmpty && this->IsObjectInList(targetListIter->second, pT))
                return STATUS_CODE_ALREADY_PRESENT;

            targetListIter->second->push_back(pT);
            this->OnObjectAddedToList(pT, targetListIter->second, std::prev(targetListIter->second->end()));
        }

        sourceListIter->second->clear();
    }
    else
    {
        if ((sourceListIter->second == pObjectSubset) || (targetListIter->second == pObjectSubset))
            return STATUS_CODE_INVALID_PARAMETER;

        for (const T *const pT : *pObjectSubset)
        {
            typename ObjectList::iterator objectIter = this->FindObjectInList(sourceListIter->second, pT);

            if (sourceListIter->second->end() == objectIter)
                return STATUS_CODE_NOT_FOUND;

            if (this->IsObjectInList(targetListIter->second, pT))
                return STATUS_CODE_ALREADY_PRESENT;

            targetListIter->second->push_back(pT);
            objectIter = sourceListIter->second->erase(objectIter);
            this->OnObjectAddedToList(pT, targetListIter->second, std::prev(targetListIter->second->end()));
        }
    }

    m_canMakeNewObjects = false;
    Manager<T>::BumpStateEpoch();
    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::TemporarilyReplaceCurrentList(const std::string &listName)
{
    if (Manager<T>::m_nameToListMap.end() == Manager<T>::m_nameToListMap.find(listName))
        return STATUS_CODE_NOT_FOUND;

    m_canMakeNewObjects = false;
    if (Manager<T>::m_currentListName != listName)
    {
        Manager<T>::m_currentListName = listName;
        Manager<T>::BumpStateEpoch();
    }
    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::ReorderCurrentList(const ObjectList &orderedList)
{
    typename Manager<T>::NameToListMap::iterator listIter = Manager<T>::m_nameToListMap.find(Manager<T>::m_currentListName);

    if (Manager<T>::m_nameToListMap.end() == listIter)
        return STATUS_CODE_NOT_FOUND;

    if (listIter->second == &orderedList)
        return STATUS_CODE_SUCCESS;

    if (listIter->second->size() != orderedList.size())
        return STATUS_CODE_INVALID_PARAMETER;

    *listIter->second = orderedList;
    for (typename ObjectList::iterator it = listIter->second->begin(), itEnd = listIter->second->end(); it != itEnd; ++it)
        this->OnObjectAddedToList(*it, listIter->second, it);
    Manager<T>::BumpStateEpoch();
    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::DeleteObject(const T *const pT, const std::string &listName)
{
    typename Manager<T>::NameToListMap::iterator listIter = Manager<T>::m_nameToListMap.find(listName);

    if (Manager<T>::m_nameToListMap.end() == listIter)
        return STATUS_CODE_NOT_FOUND;

    typename ObjectList::iterator deletionIter = this->FindObjectInList(listIter->second, pT);

    if (listIter->second->end() == deletionIter)
        return STATUS_CODE_NOT_FOUND;

    deletionIter = listIter->second->erase(deletionIter);
    delete pT;
    Manager<T>::BumpStateEpoch();

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::DeleteObjects(const ObjectList &objectList, const std::string &listName)
{
    typename Manager<T>::NameToListMap::iterator listIter = Manager<T>::m_nameToListMap.find(listName);

    if (Manager<T>::m_nameToListMap.end() == listIter)
        return STATUS_CODE_NOT_FOUND;

    if (listIter->second == &objectList)
        return STATUS_CODE_INVALID_PARAMETER;

    for (const T *const pT : objectList)
    {
        typename ObjectList::iterator deletionIter = this->FindObjectInList(listIter->second, pT);

        if (listIter->second->end() == deletionIter)
            return STATUS_CODE_NOT_FOUND;

        deletionIter = listIter->second->erase(deletionIter);
        delete pT;
        Manager<T>::BumpStateEpoch();
    }

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::DeleteTemporaryObjects(const Algorithm *const pAlgorithm, const std::string &temporaryListName)
{
    if (Manager<T>::m_savedLists.end() != Manager<T>::m_savedLists.find(temporaryListName))
        return STATUS_CODE_NOT_ALLOWED;

    typename Manager<T>::AlgorithmInfoMap::const_iterator algorithmIter = Manager<T>::m_algorithmInfoMap.find(pAlgorithm);

    if (Manager<T>::m_algorithmInfoMap.end() == algorithmIter)
        return STATUS_CODE_NOT_FOUND;

    if (algorithmIter->second.m_temporaryListNames.end() == algorithmIter->second.m_temporaryListNames.find(temporaryListName))
        return STATUS_CODE_NOT_ALLOWED;

    typename Manager<T>::NameToListMap::iterator listIter = Manager<T>::m_nameToListMap.find(temporaryListName);

    if (Manager<T>::m_nameToListMap.end() == listIter)
        return STATUS_CODE_FAILURE;

    for (const T *const pT : *listIter->second)
        delete pT;

    listIter->second->clear();
    Manager<T>::BumpStateEpoch();
    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::GetResetDeletionObjects(const Algorithm *const pAlgorithm, ObjectList &objectList) const
{
    typename Manager<T>::AlgorithmInfoMap::const_iterator algorithmIter = Manager<T>::m_algorithmInfoMap.find(pAlgorithm);

    if (Manager<T>::m_algorithmInfoMap.end() == algorithmIter)
        return STATUS_CODE_NOT_FOUND;

    for (const std::string &temporaryListName : algorithmIter->second.m_temporaryListNames)
    {
        typename Manager<T>::NameToListMap::const_iterator listIter = Manager<T>::m_nameToListMap.find(temporaryListName);

        if (Manager<T>::m_nameToListMap.end() == listIter)
            return STATUS_CODE_FAILURE;

        objectList.insert(objectList.end(), listIter->second->begin(), listIter->second->end());
    }

    return STATUS_CODE_SUCCESS;
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::ResetCurrentListToAlgorithmInputList(const Algorithm *const pAlgorithm)
{
    m_canMakeNewObjects = false;
    return Manager<T>::ResetCurrentListToAlgorithmInputList(pAlgorithm);
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::ReplaceCurrentAndAlgorithmInputLists(const Algorithm *const pAlgorithm, const std::string &listName)
{
    m_canMakeNewObjects = false;
    return Manager<T>::ReplaceCurrentAndAlgorithmInputLists(pAlgorithm, listName);
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::DropCurrentList(const Algorithm *const pAlgorithm)
{
    m_canMakeNewObjects = false;
    return Manager<T>::DropCurrentList(pAlgorithm);
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::RenameList(const std::string &oldListName, const std::string &newListName)
{
    if (m_canMakeNewObjects)
        return STATUS_CODE_NOT_ALLOWED;

    return Manager<T>::RenameList(oldListName, newListName);
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::ResetAlgorithmInfo(const Algorithm *const pAlgorithm, bool isAlgorithmFinished)
{
    ObjectList objectList;
    PANDORA_RETURN_RESULT_IF(STATUS_CODE_SUCCESS, !=, this->GetResetDeletionObjects(pAlgorithm, objectList));

    for (const T *const pT : objectList)
        delete pT;

    m_canMakeNewObjects = false;
    return Manager<T>::ResetAlgorithmInfo(pAlgorithm, isAlgorithmFinished);
}

//------------------------------------------------------------------------------------------------------------------------------------------

template<typename T>
StatusCode AlgorithmObjectManager<T>::EraseAllContent()
{
    for (const typename Manager<T>::NameToListMap::value_type &mapEntry : Manager<T>::m_nameToListMap)
    {
        for (const T *const pT : *mapEntry.second)
            delete pT;
    }

    m_canMakeNewObjects = false;
    return Manager<T>::EraseAllContent();
}

//------------------------------------------------------------------------------------------------------------------------------------------
//------------------------------------------------------------------------------------------------------------------------------------------

template class AlgorithmObjectManager<Cluster>;
template class AlgorithmObjectManager<ParticleFlowObject>;
template class AlgorithmObjectManager<Vertex>;

} // namespace pandora
